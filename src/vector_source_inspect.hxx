#pragma once
// Source coordinates and explicit peer-content retrieval are shared by
// numerical access methods. Neither an embedding model nor a graph is opened.
#include "common.hxx"
#include "vidb.hxx"
#include "idbobj.hxx"
#include "SentenceStore.hpp"
#include "OffsetFile.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ib_vector_inspect {

struct SourceOptions {
    std::string database;
    bool inferred_database = false;
    std::optional<size_t> label;
    std::optional<int64_t> sid;
    std::optional<uint32_t> span;
    size_t list = 12;
    size_t preview = 1024;
    bool raw = false;
};

inline uint64_t unsigned_number(const char* argument, const char* option) {
    std::string value(argument);
    if (value.empty() || value[0] == '-')
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    size_t used = 0;
    const auto parsed = std::stoull(value, &used, 10);
    if (used != value.size())
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    return parsed;
}

inline int64_t signed_number(const char* argument, const char* option) {
    std::string value(argument);
    if (value.empty())
        throw std::invalid_argument(std::string("Invalid ") + option);
    size_t used = 0;
    const auto parsed = std::stoll(value, &used, 10);
    if (used != value.size())
        throw std::invalid_argument(std::string("Invalid ") + option + ": " + value);
    return parsed;
}

inline size_t size_number(const char* argument, const char* option) {
    const auto value = unsigned_number(argument, option);
    if (value > std::numeric_limits<size_t>::max())
        throw std::out_of_range(std::string(option) + " is too large");
    return static_cast<size_t>(value);
}

// Return false only for an unrecognized option, leaving its argument
// index unchanged. Recognized malformed arguments throw.
inline bool source_option(const std::string& arg, int argc, char** argv,
                          int& i, SourceOptions& options) {
    if (arg == "--raw") {
        options.raw = true;
        return true;
    }
    if (arg != "--label" && arg != "--sid" && arg != "--span" &&
        arg != "--list" && arg != "--preview") return false;
    if (i + 1 == argc)
        throw std::invalid_argument("Missing value for " + arg);
    const char* value = argv[++i];
    if (arg == "--label") options.label = size_number(value, "--label");
    else if (arg == "--sid") options.sid = signed_number(value, "--sid");
    else if (arg == "--span") {
        const auto span = unsigned_number(value, "--span");
        if (span > std::numeric_limits<uint32_t>::max())
            throw std::out_of_range("--span is too large");
        options.span = static_cast<uint32_t>(span);
    } else if (arg == "--list") options.list = size_number(value, "--list");
    else if (arg == "--preview") options.preview = size_number(value, "--preview");
    return true;
}

inline void validate_source_options(const SourceOptions& options) {
    if (options.label && options.sid)
        throw std::invalid_argument("Choose --label or --sid, not both");
    if (options.span && !options.sid)
        throw std::invalid_argument("--span requires --sid");
    if (options.raw && !options.label && !options.sid)
        throw std::invalid_argument("--raw requires a selected source");
}

using SourceKey = std::pair<int64_t, uint32_t>;
using LabelEntry = std::pair<size_t, OffsetEntry>;
using Sources = std::map<SourceKey, std::vector<LabelEntry>>;

// Preserve non-printing bytes without assuming a C string or text encoding.
inline void print_escaped(const std::string& data, size_t limit) {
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

// Caller must exclude independent writers during OBN/source inspection.
// OBN contents are slot metadata, not a proof of live numerical visibility.
inline int inspect_sources(const SourceOptions& opt,
                           const std::filesystem::path& offsets_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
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
}

} // namespace ib_vector_inspect
