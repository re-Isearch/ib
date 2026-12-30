// Check path-only IB database inference without opening a database or HNSW.
#include "ihix_path.hxx"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void rejects(const fs::path& hix) {
    bool rejected = false;
    try {
        (void)ihix::infer_database(hix);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Unsafe or unverifiable HIX inference was accepted");
}

struct TestDirectory {
    fs::path root;

    TestDirectory() {
        const auto now = std::chrono::steady_clock::now()
                             .time_since_epoch().count();
        root = fs::temp_directory_path() /
               ("ib-ihix-path-test-" + std::to_string(now));
        fs::create_directories(root);
    }

    ~TestDirectory() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void make_file(const fs::path& path) {
    std::ofstream out(path, std::ios::binary);
    require(bool(out), "Cannot create temporary backing file");
    out << "IB FIELD CONTENT";
}

} // namespace

int main() {
    try {
        TestDirectory tmp;
        make_file(tmp.root / "TEST.006");
        require(ihix::infer_database(tmp.root / "TEST.006.hix") ==
                    tmp.root / "TEST",
                "Normal decimal field suffix was not stripped");

        make_file(tmp.root / "multi.part.0a3");
        require(ihix::infer_database(tmp.root / "multi.part.0a3.hix") ==
                    tmp.root / "multi.part",
                "Base-36 field suffix or database stem with dots failed");

        make_file(tmp.root / "DATA.9zz");
        require(ihix::infer_database(tmp.root / "DATA.9zz.hix") ==
                    tmp.root / "DATA",
                "Maximum-format base-36 field suffix failed");

        require(ihix::infer_database(tmp.root / "TEST.006.hare", ".hare") ==
                    tmp.root / "TEST", "HARE field suffix inference failed");
        rejects(tmp.root / "TEST.007.hix"); // Missing extensionless file.
        make_file(tmp.root / "TEST.abc");
        rejects(tmp.root / "TEST.abc.hix"); // Not an IB field suffix.
        make_file(tmp.root / "TEST.0A3");
        rejects(tmp.root / "TEST.0A3.hix"); // IB suffixes use lowercase.
        rejects(tmp.root / "TEST.hix");     // No per-field suffix.
        rejects(tmp.root / "TEST.006.obn"); // Wrong extension.
        fs::create_directory(tmp.root / "DIR.001");
        rejects(tmp.root / "DIR.001.hix"); // Backing path is a directory.

        std::cout << "Ihix path inference tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Ihix path inference test: " << e.what() << '\n';
        return 1;
    }
}
