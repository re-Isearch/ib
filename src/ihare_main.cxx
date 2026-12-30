/*
 * IHARE: read-only Schmate HARE manifest / IB source inspector.
 * No numerical index admission, GGUF, graph, queue recovery or writes.
 */
#include <iostream>

#if !defined(VECTOR_INDEX) || !defined(IB_HAVE_HARE_INSPECTOR)

extern "C" int _Ihare_main(int, char**) {
    std::cerr << "Ihare: HARE metadata support is disabled in this build; "
                 "the inspector is unavailable (no action taken).\n";
    return 0;
}

#else

#include "vector_source_inspect.hxx"
#include "ihix_path.hxx"
#include "ihix_header.hxx"
#include "VectorDiscovery.hpp"
#include "hnswlib/hare/hare_manifest.h"
#include "hnswlib/hare/hare_queue_contract.h"

namespace {
namespace fs = std::filesystem;
namespace hare = hnswlib::hare;

struct Options : ib_vector_inspect::SourceOptions {
    fs::path root;
    bool header_only = false;
    bool sources = false;
    bool audit_metadata = false;
    size_t segments = 12;
};

void usage(const char* program) {
    std::cerr
        << "Usage: " << program << " <index.hare> [options]\n"
        << "       " << program << " <IB-database> <index.hare> [options]\n"
        << "Inspect one HARE manifest and its saved codec/model identity.\n"
        << "Default: metadata only; no OBN, numerical payload or model open.\n\n"
        << "  --header-only     Summary only (omit individual segment lines)\n"
        << "  --segments N      Show first N active segments (default 12)\n"
        << "  --audit-metadata  Check active label/offset companions (not vector payload)\n"
        << "  --sources         List current OBN slots by logical (SID,span)\n"
        << "  --label N         Retrieve the IB source for current OBN slot N\n"
        << "  --sid N           Retrieve an IB source by GP\n"
        << "  --span N          Disambiguate sources with the same SID\n"
        << "  --list N          Show first N OBN sources (default 12)\n"
        << "  --preview N       Max preview bytes (default 1024)\n"
        << "  --raw             Print selected source bytes after metadata\n"
        << "  --help            Show help\n\n"
        << "Source options require a quiescent database (writers stopped).\n"
        << "Physical committed rows and populated OBN slots are not live hit counts.\n"
        << "See docs/Ihare.md for details.\n";
}

fs::path root_path(const char* argument) {
    fs::path path(argument);
    if (path.filename().empty() && path.has_relative_path()) path=path.parent_path();
    return path;
}

Options parse_options(int argc, char** argv) {
    if (argc < 2) throw std::invalid_argument("Expected a HARE directory");
    Options options;
    const auto first=root_path(argv[1]);
    int start;
    if (first.extension()==".hare") {
        options.root=first;
        start=2;
    } else {
        if (argc<3 || argv[1][0]=='-' || argv[2][0]=='-')
            throw std::invalid_argument("Expected <IB-database> <index.hare>, or <index.hare>");
        options.database=argv[1];
        options.root=root_path(argv[2]);
        start=3;
    }
    if (options.root.extension()!=".hare")
        throw std::invalid_argument("Expected a .hare directory");
    for (int i=start;i<argc;++i) {
        const std::string arg(argv[i]);
        if (arg=="--header-only") options.header_only=true;
        else if (arg=="--sources") options.sources=true;
        else if (arg=="--audit-metadata") options.audit_metadata=true;
        else if (arg=="--segments") {
            if (++i==argc) throw std::invalid_argument("Missing value for --segments");
            options.segments=ib_vector_inspect::size_number(argv[i],"--segments");
        } else if (ib_vector_inspect::source_option(arg,argc,argv,i,options)) {
            options.sources=true;
        } else throw std::invalid_argument("Unknown option "+arg);
    }
    ib_vector_inspect::validate_source_options(options);
    if (options.header_only && (options.sources || options.audit_metadata))
        throw std::invalid_argument("--header-only cannot be combined with source or audit options");
    // Pure metadata inspection works without IB or OBN. Infer the
    // database only when source content is actually requested.
    if ((options.label || options.sid) && options.database.empty()) {
        options.database=ihix::infer_database(options.root,".hare").string();
        options.inferred_database=true;
    }
    return options;
}

void inspect_manifest(const Options& opt, const hare::ManifestStore& store,
                      const hare::SegmentManifest& manifest) {
    using namespace hnswlib;
    const auto& spec=manifest.spec;
    size_t rows=0;
    for (const auto& entry : manifest.entries) {
        if (entry.rows>std::numeric_limits<size_t>::max()-rows)
            throw std::length_error("HARE manifest row count overflow");
        rows+=entry.rows;
    }
    // HARESNAP v2: one packed coarse bit per dimension, four binary32
    // factors and R packed residual bits per dimension per row.
    const size_t code_bytes=spec.dimension/8+16+spec.dimension*spec.residual_bits/8;
    std::cout << "HARE: " << opt.root << '\n'
              << "Manifest: HAREMAN1 (metadata only)\n"
              << "  Generation: " << manifest.generation << '\n'
              << "  Dimension: " << spec.dimension << '\n'
              << "  Metric: squared L2\n"
              << "  Coarse encoding: 1 bit/dimension\n"
              << "  Residual bits: " << spec.residual_bits << '\n'
              << "  Transform seed: " << spec.transform_seed << '\n'
              << "  Encoded payload per row: " << code_bytes << " bytes (HARESNAP v2)\n"
              << "  Bound metadata per row: " << hare::bound_metadata_bytes << " bytes\n"
              << "  Active segments: " << manifest.entries.size() << '\n'
              << "  Physical committed rows: " << rows << " (not live IB hits)\n";

    const auto config_path=opt.root/"config.bin";
    if (fs::symlink_status(config_path).type()==fs::file_type::not_found) {
        std::cout << "  Model identifier: not recorded (legacy root without creation config)\n";
    } else {
        auto stem=opt.root;
        stem.replace_extension();
        const auto saved=schmate::read_hare_creation_config(stem.string());
        if (!saved || saved->model_name.empty() ||
            static_cast<unsigned>(saved->hare.residual)!=spec.residual_bits ||
            saved->hare.seed!=spec.transform_seed)
            throw std::runtime_error("HARE creation config/manifest identity mismatch");
        std::cout << "  Model identifier: "
                  << ihix::escaped_header_identifier(saved->model_name) << '\n'
                  << "  Saved search: "
                  << (saved->hare.search==HareSearch::Exhaustive?"exhaustive":"two-stage")
                  << ", k=" << saved->default_k;
        if (saved->hare.search==HareSearch::TwoStage)
            std::cout << ", candidates=" << saved->hare.candidates;
        std::cout << " (creation config)\n";
    }
    std::cout << "  Upstream vector norms: not recorded\n"
              << "  Source policy: "
              << (hare::detail::SourceStateLock::is_append_only(opt.root)
                    ? "append-only" : "not append-only (mutable/legacy)") << '\n';

    // Observational only: a queue can coexist with an already committed
    // segment during publication. Never add pending artifacts to row counts.
    size_t pending=0;
    for (const auto& entry : fs::directory_iterator(opt.root))
        if (entry.path().filename().string().rfind(hare::detail::pending_prefix,0)==0)
            ++pending;
    std::cout << "  Observed pending queue artifacts: " << pending
              << " (may overlap committed segments)\n";

    if (!opt.header_only) {
        const size_t limit=std::min(opt.segments,manifest.entries.size());
        for (size_t i=0;i<limit;++i) {
            const auto& entry=manifest.entries[i];
            std::cout << "  segment[" << i << "] " << entry.name
                      << " rows=" << entry.rows << '\n';
        }
        if (limit<manifest.entries.size())
            std::cout << "  ... " << manifest.entries.size()-limit << " more active segments\n";
    }
    if (opt.audit_metadata) {
        size_t checked=0;
        store.visit_metadata(manifest,[&](size_t,const OffsetEntry&) { ++checked; });
        if (checked!=rows) throw std::runtime_error("HARE metadata row count mismatch");
        std::cout << "Active bundle metadata audit: " << checked
                  << " rows checked (numerical payload checksum not verified)\n";
    }
}

} // namespace

extern "C" int _Ihare_main(int argc, char** argv) {
    if (argc<=1 || (argc==2 && (std::string(argv[1])=="--help" ||
                               std::string(argv[1])=="help"))) {
        usage(argv[0]);
        return 0;
    }
    Options opt;
    try {
        opt=parse_options(argc,argv);
    } catch (const std::exception& e) {
        std::cerr << "Ihare: " << e.what() << '\n';
        usage(argv[0]);
        return 2;
    }
    try {
        const hare::ManifestStore store(opt.root);
        const auto manifest=store.read();
        inspect_manifest(opt,store,manifest);
        if (!opt.sources) return 0;
        auto offsets=opt.root;
        offsets.replace_extension(".obn");
        std::cout << "Current OBN slots (quiescent database required; not a visibility audit)\n";
        return ib_vector_inspect::inspect_sources(opt,offsets);
    } catch (const std::exception& e) {
        std::cerr << "Ihare: " << e.what() << '\n';
        return 1;
    }
}

#endif
