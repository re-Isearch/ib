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

struct Options {
    std::string database;
    std::filesystem::path hix;
    bool inferred_database = false;
    bool header_only = false;
    std::optional<size_t> label;
    std::optional<int64_t> sid;
    std::optional<uint32_t> span;
    size_t list = 12;
    size_t preview = 1024;
    bool raw = false;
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

uint64_t unsigned_number(const char* argument, const char* option) {
    std::string value(argument);
    if (value.empty() || value[0] == '-')
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    size_t used = 0;
    const auto parsed = std::stoull(value, &used, 10);
    if (used != value.size())
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    return parsed;
}

int64_t signed_number(const char* argument, const char* option) {
    std::string value(argument);
    if (value.empty())
        throw std::invalid_argument(std::string("Invalid ") + option);
    size_t used = 0;
    const auto parsed = std::stoll(value, &used, 10);
    if (used != value.size())
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    return parsed;
}

size_t size_number(const char* argument, const char* option) {
    const auto value = unsigned_number(argument, option);
    if (value > std::numeric_limits<size_t>::max())
        throw std::out_of_range(std::string(option) + " is too large");
    return static_cast<size_t>(value);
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
        if (arg == "--raw") {
            options.raw = true;
            continue;
        }
        if (arg == "--header-only") {
            options.header_only = true;
            continue;
        }
        if (arg != "--label" && arg != "--sid" && arg != "--span" &&
            arg != "--list" && arg != "--preview")
            throw std::invalid_argument("Unknown option " + arg);
        if (i + 1 == argc)
            throw std::invalid_argument("Missing value for " + arg);
        const char* value = argv[++i];
        if (arg == "--label") {
            options.label = size_number(value, "--label");
        } else if (arg == "--sid") {
            options.sid = signed_number(value, "--sid");
        } else if (arg == "--span") {
            const auto span = unsigned_number(value, "--span");
            if (span > std::numeric_limits<uint32_t>::max())
                throw std::out_of_range("--span is too large");
            options.span = static_cast<uint32_t>(span);
        } else if (arg == "--list") {
            options.list = size_number(value, "--list");
        } else if (arg == "--preview") {
            options.preview = size_number(value, "--preview");
        } else {
            throw std::invalid_argument("Unknown option " + arg);
        }
    }

    if (options.header_only &&
        (options.label || options.sid || options.span || options.raw))
        throw std::invalid_argument(
            "--header-only cannot be combined with source-selection options");
    if (first.extension() == ".hix" && !options.header_only) {
        options.database = ihix::infer_database(first).string();
        options.inferred_database = true;
    }
    if (options.label && options.sid)
        throw std::invalid_argument("Choose --label or --sid, not both");
    if (options.span && !options.sid)
        throw std::invalid_argument("--span requires --sid");
    if (options.raw && !options.label && !options.sid)
        throw std::invalid_argument("--raw requires a selected source");
    return options;
}

using SourceKey = std::pair<int64_t, uint32_t>;
using LabelEntry = std::pair<size_t, OffsetEntry>;
using Sources = std::map<SourceKey, std::vector<LabelEntry>>;

// Preserve non-printing bytes without assuming a C string or text encoding.
void print_escaped(const std::string& data, size_t limit) {
    const size_t count = std::min(limit, data.size());
    const auto old_flags = std::cout.flags();
    const auto old_fill = std::cout.fill();
    for (size_t n = 0; n < count; ++n) {
        const unsigned char c = static_cast<unsigned char>(data[n]);
        switch (c) {
            case '\n': std::cout << "\\n"; break;
            case '\r': std::cout << "\\r"; break;
            case '\t': std::cout << "\\t"; break;
            case '\\': std::cout << "\\\\"; break;
            default:
                if (c >= 32 && c != 127) {
                    // Preserve UTF-8 byte sequences in ordinary text.
                    std::cout << static_cast<char>(c);
                } else {
                    std::cout << "\\x" << std::hex << std::setw(2)
                              << std::setfill('0') << static_cast<unsigned>(c)
                              << std::dec;
                }
        }
    }
    std::cout.flags(old_flags);
    std::cout.fill(old_fill);
    if (count < data.size())
        std::cout << "... (" << (data.size() - count) << " more bytes)";
    std::cout << '\n';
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
        if (!fs::is_regular_file(offsets_path, ec) || ec)
            throw std::runtime_error("Missing OBN sidecar: " +
                                     offsets_path.string());

        // Read-only mmap. Do not initialize, extend, rewrite, or shrink OBN.
        OffsetFile offsets(offsets_path.string(), 0, /*read_only=*/true);
        Sources sources;
        size_t labels = 0;
        offsets.for_each([&](size_t label, const OffsetEntry& entry) {
            sources[{entry.sid, entry.span}].emplace_back(label, entry);
            ++labels;
        });

        std::cout << "OBN: " << offsets_path << '\n';
        if (opt.inferred_database)
            std::cout << "IB database (inferred): " << opt.database << '\n';
        std::cout << "Entries: " << labels << ", logical sources (SID,span): "
                  << sources.size() << '\n';

        size_t displayed = 0;
        for (const auto& source : sources) {
            if (displayed++ == opt.list) break;
            std::cout << "  sid=" << source.first.first
                      << " span=" << source.first.second
                      << " chunks=" << source.second.size()
                      << " first-label=" << source.second.front().first << '\n';
        }

        if (!opt.label && !opt.sid)
            return 0;

        Sources::const_iterator selected = sources.end();
        if (opt.label) {
            for (auto iter = sources.begin(); iter != sources.end(); ++iter) {
                for (const auto& label_entry : iter->second) {
                    if (label_entry.first == *opt.label) {
                        selected = iter;
                        break;
                    }
                }
                if (selected != sources.end()) break;
            }
        } else if (opt.span) {
            selected = sources.find({*opt.sid, *opt.span});
        } else {
            size_t matching = 0;
            for (auto iter = sources.begin(); iter != sources.end(); ++iter) {
                if (iter->first.first == *opt.sid) {
                    ++matching;
                    selected = iter;
                }
            }
            if (matching > 1)
                throw std::runtime_error("SID refers to multiple field spans; "
                                         "specify --span or use --label");
        }
        if (selected == sources.end())
            throw std::runtime_error("Requested source not present in the OBN");

        // Explicit IB database, search-only. No embedder or HNSW graph open.
        VIDB database(STRING(opt.database.c_str()), /*Searching=*/true);
        if (database.GetIDBCount() != 1)
            throw std::runtime_error("This inspector requires a single physical IB database");
        IDBOBJ* idb = database.GetIDB(1);
        if (!idb || !idb->Ok())
            throw std::runtime_error("Cannot open IB database for source retrieval: " +
                                     opt.database);

        auto store = SentenceStoreFactory::CreateBridgeStore(idb);
        if (!store || !store->open(StoreOpenMode::ReadOnly))
            throw std::runtime_error("Cannot open the IB SentenceStore bridge");

        const auto key = selected->first;
        std::vector<OffsetEntry> chunks;
        chunks.reserve(selected->second.size());
        for (const auto& chunk : selected->second)
            chunks.push_back(chunk.second);

        // Fetch once for the logical (SID, span), never once per vector label.
        const std::string content = store->get_source(key.first, chunks);
        std::cout << "Selected: sid=" << key.first << " span=" << key.second
                  << " chunk-labels=" << chunks.size()
                  << " bytes=" << content.size() << '\n';

        // IB's peer lookup is diagnostic; overlapping fields need not
        // yield a unique or authoritative field name here.
        if (key.first >= 0 &&
            key.first <= std::numeric_limits<int64_t>::max() - key.second) {
            STRING field;
            const FC peer = idb->GetPeerFc(
                FC(key.first, key.first + key.second), &field);
            if (!field.IsEmpty()) {
                std::cout << "IB peer field: " << field.c_str()
                          << " [" << peer.GetFieldStart()
                          << "," << peer.GetFieldEnd() << "]\n";
            }
        }

        if (opt.raw) {
            std::cout.write(content.data(),
                            static_cast<std::streamsize>(content.size()));
        } else {
            std::cout << "Content: ";
            print_escaped(content, opt.preview);
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Ihix: " << ex.what() << '\n';
        return 1;
    }
}

#endif // VECTOR_INDEX
