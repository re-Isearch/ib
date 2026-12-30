/*
 * IHIX: read-only Schmate sidecar inspector hosted by the IB engine.
 * _Ihix_main is callable from both the Ihix wrapper and quarry dispatch.
 *
 * The binary is present in both build variants. When VECTOR_INDEX is not
 * compiled in it is deliberately inert and has no Schmate dependency.
 */

#include <iostream>

#ifndef VECTOR_INDEX

extern "C" int _Ihix_main(int, char**) {
    std::cerr << "Ihix: VECTOR_INDEX is disabled in this IB/CoreQuarry build; "
                 "the HIX inspector is unavailable (no action taken).\n";
    return 0;
}

#else // VECTOR_INDEX

#include "common.hxx"
#include "vidb.hxx"
#include "idbobj.hxx"

#include "SentenceStore.hpp"
#include "OffsetFile.hpp"
#include "ihix_path.hxx"
#include "ihix_header.hxx"
#include "vector_source_inspect.hxx"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Options : ib_vector_inspect::SourceOptions {
    std::filesystem::path hix;
    bool header_only = false;
};

void usage(const char* program) {
    std::cerr
        << "Usage: " << program << " <IB-database> <index.hix> [options]\n"
        << "       " << program << " <index.hix> [options]\n"
        << "Inspect Schmate HIX/OBN metadata and fetch a source from IB.\n"
        << "One-argument form infers the database when the matching IB\n"
        << "field backing file (e.g. TEST.006) exists.\n\n"
        << "  --label N          Retrieve the logical source for vector label N\n"
        << "  --sid N            Retrieve source by IB GP (SID)\n"
        << "  --span N           Disambiguate sources with the same SID\n"
        << "  --list N           Show first N logical sources (default 12)\n"
        << "  --preview N        Max preview bytes (default 1024)\n"
        << "  --raw              Print source bytes after diagnostic metadata\n"
        << "  --header-only      Inspect HIX metadata without OBN or IB database\n"
        << "  --help             Show this help\n\n"
        << "Read-only. Uses the IB peer-content bridge, not a local .txt file.\n"
        << "When SID is shared by overlapping fields, use --span or --label.\n"
        << "HIX v2/v3/v4 metadata and offset entries are read-only; the\n"
        << "HNSW graph and embedding model are not loaded.\n"
        << "See docs/Ihix.md in the IB source tree for examples and limitations.\n";
}

Options parse_options(int argc, char** argv) {
    if (argc < 2)
        throw std::invalid_argument("Expected an HIX path");
    Options options;
    int first_option = 0;
    const std::filesystem::path first(argv[1]);
    if (first.extension() == ".hix") {
        options.hix = first;
        first_option = 2;
    } else {
        if (argc < 3 || argv[1][0] == '-' || argv[2][0] == '-')
            throw std::invalid_argument(
                "Expected <IB-database> <index.hix>, or <index.hix>");
        options.database = argv[1];
        options.hix = argv[2];
        first_option = 3;
    }
    if (options.hix.extension() != ".hix")
        throw std::invalid_argument("Expected a .hix file path");

    for (int i = first_option; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help")
            throw std::invalid_argument("Help requested");
        if (arg == "--header-only") {
            options.header_only = true;
            continue;
        }
        if (!ib_vector_inspect::source_option(arg, argc, argv, i, options))
            throw std::invalid_argument("Unknown option " + arg);
    }

    if (options.header_only &&
        (options.label || options.sid || options.span || options.raw))
        throw std::invalid_argument(
            "--header-only cannot be combined with source-selection options");
    if (first.extension() == ".hix" && !options.header_only) {
        options.database = ihix::infer_database(first).string();
        options.inferred_database = true;
    }
    ib_vector_inspect::validate_source_options(options);
    return options;
}

} // namespace

extern "C" int _Ihix_main(int argc, char** argv) {
    if (argc <= 1 ||
        (argc == 2 && (std::string(argv[1]) == "--help" ||
                       std::string(argv[1]) == "help"))) {
        usage(argv[0]);
        return 0;
    }

    Options opt;
    try {
        opt = parse_options(argc, argv);
    } catch (const std::exception& ex) {
        std::cerr << "Ihix: " << ex.what() << '\n';
        usage(argv[0]);
        return 2;
    }

    try {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_regular_file(opt.hix, ec) || ec ||
            fs::file_size(opt.hix, ec) == 0 || ec)
            throw std::runtime_error("HIX is missing, empty, or unreadable: " +
                                     opt.hix.string());

        // Read only the versioned metadata prefix, without allocating an
        // HNSW graph or resolving/loading an embedding model.
        const auto header = ihix::read_hix_header(opt.hix.string());
        std::cout << "HIX: " << opt.hix << '\n'
                  << "Header: Schmate HIX v"
                  << static_cast<unsigned>(header.version)
                  << " (metadata only)\n"
                  << "  Model identifier: "
                  << (header.identifier.empty()
                          ? std::string("(empty)")
                          : ihix::escaped_header_identifier(header.identifier));
        if (!header.identifier_terminated)
            std::cout << " (64-byte field without NUL terminator)";
        std::cout << '\n'
                  << "  Dimension: " << header.dimension << '\n'
                  << "  Metric: " << ihix::hix_metric_name(header.metric) << '\n'
                  << "  Index-side normalization: " << (header.normalized ? "yes" : "no") << '\n'
                  << "  Upstream vector norms: not recorded in HIX\n"
                  << "  Vector storage: "
                  << ihix::hix_storage_name(header.storage_type) << '\n'
                  << "  Quantization: "
                  << ihix::hix_quantization_name(header.quantization) << '\n'
                  << "  Optimization mode: "
                  << ihix::hix_bin_mode_name(header.bin_mode,header.version) << '\n'
                  << "  Quantizer fitted: "
                  << (header.quantizer_fitted ? "yes" : "no") << '\n'
                  << "  Rescoring: " << (header.rescoring ? "yes" : "no") << '\n'
                  << "  Matryoshka dimension: ";
        if (header.matryoshka_dim)
            std::cout << header.matryoshka_dim << '\n';
        else
            std::cout << "full (0)\n";
        std::cout << "  Graph M: " << header.M
                  << ", ef_construction: " << header.ef_construction
                  << ", ef_search: " << header.ef_search << '\n'
                  << "  Saved capacity: " << header.max_elements << '\n';

        if (opt.header_only)
            return 0;

        fs::path offsets_path = opt.hix;
        offsets_path.replace_extension(".obn");
        return ib_vector_inspect::inspect_sources(opt, offsets_path);
    } catch (const std::exception& ex) {
        std::cerr << "Ihix: " << ex.what() << '\n';
        return 1;
    }
}

#endif // VECTOR_INDEX
