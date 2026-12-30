/*
 * Conservative IB database inference from a field HIX filename.
 * This only verifies the file naming convention and the presence of the
 * corresponding IB field backing file; it does not open or modify anything.
 */
#ifndef IB_IHIX_PATH_HXX
#define IB_IHIX_PATH_HXX

#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

namespace ihix {

inline bool base36_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z');
}

// IB::ComposeDbFn(field_id) appends ".xyz" to the database stem:
// x is decimal; y and z are lowercase base-36 digits.
// The extensionless <database>.xyz is the field backing file.
inline std::filesystem::path infer_database(const std::filesystem::path& hix,
                                            const char* extension = ".hix") {
    namespace fs = std::filesystem;

    if (hix.extension() != extension)
        throw std::invalid_argument(std::string("Expected a ") + extension +
                                    " sidecar for database inference");

    fs::path field_file = hix;
    field_file.replace_extension(); // /path/TEST.006.hix -> /path/TEST.006

    const std::string suffix = field_file.extension().string();
    if (suffix.size() != 4 || suffix[0] != '.' ||
        suffix[1] < '0' || suffix[1] > '9' ||
        !base36_digit(suffix[2]) || !base36_digit(suffix[3]))
        throw std::invalid_argument(
            "Cannot infer an IB database from " + hix.string() +
            ": expected a .xyz IB field suffix before " + extension +
            ". Supply <IB-database> <index-sidecar> explicitly.");

    std::error_code ec;
    if (!fs::is_regular_file(field_file, ec))
        throw std::invalid_argument(
            "Cannot infer an IB database from " + hix.string() +
            ": matching field backing file " + field_file.string() +
            " is missing or unreadable. "
            "Supply <IB-database> <index-sidecar> explicitly.");

    fs::path database = field_file;
    database.replace_extension(); // /path/TEST.006 -> /path/TEST
    if (database.filename().empty())
        throw std::invalid_argument(
            "Cannot infer an IB database from " + hix.string());

    return database;
}

} // namespace ihix

#endif // IB_IHIX_PATH_HXX
