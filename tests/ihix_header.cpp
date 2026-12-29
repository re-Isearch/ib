// Read-only HIX header decoding against Schmate's real serializer.
// No graph, IB database, OBN sidecar, or embedding model is constructed.
#include "ihix_header.hxx"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<typename F>
void rejects(F fn, const char* message) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(message);
}

struct TemporaryHix {
    fs::path file;
    TemporaryHix() {
        const auto now = std::chrono::steady_clock::now()
                             .time_since_epoch().count();
        file = fs::temp_directory_path() /
               ("ib-ihix-header-test-" + std::to_string(now) + ".hix");
    }
    ~TemporaryHix() {
        std::error_code ec;
        fs::remove(file, ec);
    }
};

void write_meta(const fs::path& path,
                hnswlib::OptBinMode mode=hnswlib::OptBinMode::PASS) {
    hnswlib::UnifiedIndexMeta meta;
    meta.setIdentifer("all-MiniLM-L6-v2");
    meta.dim_ = 384;
    meta.metric_ = hnswlib::Metric::Cosine;
    meta.normalize_ = true;
    meta.enable_rescoring_ = false;
    meta.storage_type_ = hnswlib::StorageType::INT8;
    meta.quantization_ = hnswlib::QuantMode::NONE;
    meta.bin_mode_ = mode;
    meta.quantizer_fitted_ = true;
    meta.matryoshka_dim_ = 256;
    meta.M_ = 16;
    meta.ef_construction_ = 200;
    meta.ef_ = 32;
    meta.max_elements_ = 1024;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    require(bool(out), "could not open temporary HIX");
    require(meta.save(out), "Schmate metadata serializer failed");
}

void change_byte(const fs::path& path, size_t index, unsigned char byte) {
    std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
    require(bool(f), "could not edit temporary test fixture");
    f.seekp(static_cast<std::streamoff>(index));
    f.put(static_cast<char>(byte));
    require(bool(f), "could not edit fixture byte");
}

} // namespace

int main() {
    try {
        TemporaryHix test;
        write_meta(test.file);
        {
            const auto header = ihix::read_hix_header(test.file.string());
            require(header.version == 4, "expected current Schmate HIX v4 serializer");
            require(header.identifier == "all-MiniLM-L6-v2", "wrong model identifier");
            require(header.identifier_terminated, "model identifier not terminated");
            require(header.dimension == 384, "wrong embedding dimension");
            require(header.metric == hnswlib::Metric::Cosine, "wrong metric");
            require(header.normalized, "wrong normalization");
            require(!header.rescoring, "wrong rescoring flag");
            require(header.storage_type == hnswlib::StorageType::INT8, "wrong storage");
            require(header.quantization == hnswlib::QuantMode::NONE, "wrong quantization");
            require(header.bin_mode == hnswlib::OptBinMode::PASS, "wrong bin mode");
            require(header.quantizer_fitted, "wrong fitted flag");
            require(header.matryoshka_dim == 256, "wrong matryoshka dimension");
            require(header.M == 16 && header.ef_construction == 200 &&
                    header.ef_search == 32, "wrong HNSW parameters");
            require(header.max_elements == 1024, "wrong capacity");
            require(ihix::hix_storage_name(header.storage_type) == "INT8",
                    "storage name differs");
        }

        // The metadata prefix is identical across v2-v4, but optimization
        // IDs are version-specific. The current real serializer supplies
        // every field; patch only the version byte to exercise historical
        // prefixes (never convert a graph by editing its version).
        struct ModeCase { uint8_t version; int id; const char* name; };
        const ModeCase modes[] = {
            {2,0,"pass"}, {2,5,"RaBitQ (legacy residual-binary)"},
            {2,6,"RaBitQEx (legacy residual-binary extended)"},
            {3,5,"RaBitQ (legacy residual-binary)"},
            {3,6,"RaBitQEx (legacy residual-binary extended)"}, {3,7,"RaBitQ"},
            {4,0,"pass"}, {4,1,"standard"}, {4,2,"better"}, {4,3,"centroid"},
            {4,4,"rotational"}, {4,5,"RaBitQ"}, {4,6,"ResidualBin"},
            {4,7,"ResidualBinEx"}, {4,8,"RaBitQCentroid"}, {4,9,"RaBitQEx"}
        };
        for (const auto& fixture : modes) {
            write_meta(test.file,static_cast<hnswlib::OptBinMode>(fixture.id));
            change_byte(test.file,4,fixture.version);
            const auto header=ihix::read_hix_header(test.file.string());
            require(header.version==fixture.version &&
                    static_cast<int>(header.bin_mode)==fixture.id &&
                    ihix::hix_bin_mode_name(header.bin_mode,header.version)==fixture.name &&
                    header.dimension==384 && header.max_elements==1024,
                    "version-specific optimization mode/prefix mismatch");
        }
        for (const ModeCase fixture : {ModeCase{2,7,""},ModeCase{3,8,""},
                                       ModeCase{4,10,""},ModeCase{4,-1,""}}) {
            write_meta(test.file,static_cast<hnswlib::OptBinMode>(fixture.id));
            change_byte(test.file,4,fixture.version);
            rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                    "unknown optimization ID accepted for version");
        }

        // Header-only test: the fixture has no HNSW payload whatsoever.
        // This is intentional; the inspector never attempts a graph load.
        change_byte(test.file, 0, 0);
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "damaged magic was accepted");

        write_meta(test.file);
        change_byte(test.file, 4, 5); // Unknown future metadata version
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "unsupported metadata version was accepted");

        write_meta(test.file);
        fs::resize_file(test.file, fs::file_size(test.file)-1);
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "truncated final metadata field was accepted");

        write_meta(test.file);
        fs::resize_file(test.file, 72);
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "truncated metadata was accepted");

        write_meta(test.file);
        // Reject unrecognized enum values and malformed serialized bools.
        const size_t metric_offset = sizeof(uint32_t) + sizeof(uint8_t) +
                                     HFModelMap::MAX_MODEL_ID_LENGTH;
        change_byte(test.file, metric_offset, 127);
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "unknown metric enum was accepted");

        write_meta(test.file);
        const size_t normalize_offset = metric_offset +
                                        sizeof(hnswlib::Metric) + sizeof(size_t);
        change_byte(test.file, normalize_offset, 2);
        rejects([&] { (void)ihix::read_hix_header(test.file.string()); },
                "invalid bool representation was accepted");

        write_meta(test.file);
        {
            std::fstream stream(test.file, std::ios::binary |
                                           std::ios::in | std::ios::out);
            require(bool(stream), "cannot open bounded-name fixture");
            stream.seekp(5);
            const std::string full_id(HFModelMap::MAX_MODEL_ID_LENGTH, 'X');
            stream.write(full_id.data(),
                         static_cast<std::streamsize>(full_id.size()));
            require(bool(stream), "cannot write bounded-name fixture");
        }
        const auto full = ihix::read_hix_header(test.file.string());
        require(!full.identifier_terminated, "unterminated identifier was missed");
        require(full.identifier.size() == HFModelMap::MAX_MODEL_ID_LENGTH,
                "unterminated identifier read beyond its fixed field");

        std::cout << "Ihix header decoding tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Ihix header decoding test: " << e.what() << '\n';
        return 1;
    }
}
