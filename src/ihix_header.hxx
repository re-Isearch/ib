/*
 * Read-only Schmate HIX v2 metadata decoder.
 *
 * The HIX starts with a field-by-field UnifiedIndexMeta::save() stream,
 * NOT a raw sizeof(UnifiedIndexMeta) dump. Read only the serialized fields,
 * in their actual order. Never instantiate an HNSW graph or embedder.
 *
 * This utility is included only by VECTOR_INDEX code.
 */
#ifndef IB_IHIX_HEADER_HXX
#define IB_IHIX_HEADER_HXX

#include "unified_hnsw.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <istream>
#include <limits>
#include <type_traits>
#include <stdexcept>
#include <string>

namespace ihix {

struct HixHeader {
    uint8_t version = 0;
    std::string identifier;
    bool identifier_terminated = true;

    hnswlib::Metric metric = hnswlib::Metric::L2;
    size_t dimension = 0;
    bool normalized = false;
    bool rescoring = false;
    hnswlib::QuantMode quantization = hnswlib::QuantMode::NONE;
    hnswlib::OptBinMode bin_mode = hnswlib::OptBinMode::STANDARD;
    hnswlib::StorageType storage_type = hnswlib::StorageType::FLOAT32;
    bool quantizer_fitted = false;
    uint32_t matryoshka_dim = 0;

    size_t M = 0;
    size_t ef_construction = 0;
    size_t ef_search = 0;
    size_t max_elements = 0;
};

// This is deliberately separate from UnifiedIndexMeta::load():
// that routine produces log messages, assumes a NUL-terminated identifier,
// and is intended for loading a graph. A diagnostic decoder must be bounded.
template<typename T>
inline void hix_read_exact(std::istream& in, T& result, const char* field) {
    static_assert(std::is_trivially_copyable<T>::value,
                  "HIX metadata fields must be trivially copyable");
    if (!in.read(reinterpret_cast<char*>(&result), sizeof(result)))
        throw std::runtime_error(std::string("Truncated HIX metadata at ") + field);
}

inline bool hix_read_bool(std::istream& in, const char* field) {
    static_assert(sizeof(bool) == sizeof(uint8_t),
                  "Unsupported bool layout for this HIX format");
    uint8_t value = 0;
    hix_read_exact(in, value, field);
    if (value > 1)
        throw std::runtime_error(std::string("Invalid HIX boolean at ") + field);
    return value != 0;
}

inline std::string hix_metric_name(hnswlib::Metric metric) {
    using M = hnswlib::Metric;
    switch (metric) {
        case M::L1: return "L1";
        case M::L2: return "L2";
        case M::IP: return "IP";
        case M::Cosine: return "Cosine";
    }
    throw std::runtime_error("Unrecognized HIX metric");
}

inline std::string hix_quantization_name(hnswlib::QuantMode mode) {
    using Q = hnswlib::QuantMode;
    switch (mode) {
        case Q::NONE:   return "NONE";
        case Q::BIN1:   return "BIN1";
        case Q::INT158: return "INT158";
        case Q::INT4:   return "INT4";
        case Q::INT8:   return "INT8";
        case Q::INT16:  return "INT16";
        case Q::FP16:   return "FP16";
        case Q::BF16:   return "BF16";
    }
    throw std::runtime_error("Unrecognized HIX quantization mode");
}

inline std::string hix_bin_mode_name(hnswlib::OptBinMode mode) {
    using B = hnswlib::OptBinMode;
    switch (mode) {
        case B::PASS:            return "pass";
        case B::STANDARD:        return "standard";
        case B::BETTER:          return "better";
        case B::CENTROID:        return "centroid";
        case B::ROTATIONAL:      return "rotational";
        case B::RABITQ:          return "RaBitQ";
        case B::RESIDUAL_BIN_EXTENDED: return "ResidualBinEx";
    }
    throw std::runtime_error("Unrecognized HIX optimization mode");
}

inline std::string hix_storage_name(hnswlib::StorageType storage) {
    using S = hnswlib::StorageType;
    switch (storage) {
        case S::BIN1:    return "BIN1";
        case S::INT2:    return "INT2";
        case S::INT3:    return "INT3";
        case S::INT4:    return "INT4";
        case S::FP4:     return "FP4";
        case S::INT5:    return "INT5";
        case S::INT6:    return "INT6";
        case S::INT8:    return "INT8";
        case S::INT16:   return "INT16";
        case S::INT32:   return "INT32";
        case S::INT64:   return "INT64";
        case S::FP16:    return "FP16";
        case S::BF16:    return "BF16";
        case S::FLOAT32:return "FP32";
        case S::FLOAT64:return "FP64";
    }
    throw std::runtime_error("Unrecognized HIX storage type");
}

inline HixHeader read_hix_header(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Cannot open HIX for metadata read: " + path);

    const uint32_t expected_magic = sizeof(size_t) == sizeof(uint64_t)
                                         ? 0x484E5357U : 0x57534E48U;
    const uint8_t expected_version = 2;

    uint32_t magic = 0;
    hix_read_exact(in, magic, "magic");
    if (magic != expected_magic)
        throw std::runtime_error("Invalid HIX magic (or incompatible native word size)");

    HixHeader result;
    hix_read_exact(in, result.version, "version");
    if (result.version != expected_version)
        throw std::runtime_error(
            "Unsupported HIX metadata version " + std::to_string(result.version) +
            " (this inspector supports v2)");

    char id[HFModelMap::MAX_MODEL_ID_LENGTH] = {};
    if (!in.read(id, sizeof(id)))
        throw std::runtime_error("Truncated HIX metadata at model identifier");
    const auto end = std::find(std::begin(id), std::end(id), '\0');
    result.identifier_terminated = end != std::end(id);
    result.identifier.assign(id, end);

    hix_read_exact(in, result.metric, "metric");
    hix_read_exact(in, result.dimension, "dimension");
    result.normalized = hix_read_bool(in, "normalize");
    result.rescoring = hix_read_bool(in, "enable_rescoring");
    hix_read_exact(in, result.quantization, "quantization");
    hix_read_exact(in, result.bin_mode, "optimization mode");
    hix_read_exact(in, result.storage_type, "storage type");
    result.quantizer_fitted = hix_read_bool(in, "quantizer_fitted");
    hix_read_exact(in, result.matryoshka_dim, "matryoshka_dim");
    hix_read_exact(in, result.M, "M");
    hix_read_exact(in, result.ef_construction, "ef_construction");
    hix_read_exact(in, result.ef_search, "ef");
    hix_read_exact(in, result.max_elements, "max_elements");

    // Validate without constructing an index. Also reject unknown enum values.
    (void)hix_metric_name(result.metric);
    (void)hix_quantization_name(result.quantization);
    (void)hix_bin_mode_name(result.bin_mode);
    (void)hix_storage_name(result.storage_type);
    if (result.dimension == 0 || result.max_elements == 0)
        throw std::runtime_error("Invalid HIX dimension/capacity in metadata");
    if (result.matryoshka_dim > result.dimension)
        throw std::runtime_error("HIX matryoshka dimension exceeds full dimension");

    return result;
}

inline std::string escaped_header_identifier(const std::string& identifier) {
    // A corrupted or binary model ID must not inject terminal control codes.
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : identifier) {
        if (c >= 32 && c != 127 && c != '\\') {
            out.push_back(static_cast<char>(c));
        } else if (c == '\\') {
            out += "\\\\";
        } else {
            out += "\\x";
            out.push_back(digits[c >> 4]);
            out.push_back(digits[c & 0x0F]);
        }
    }
    return out;
}

} // namespace ihix

#endif // IB_IHIX_HEADER_HXX
