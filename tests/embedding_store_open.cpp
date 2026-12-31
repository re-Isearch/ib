// Regression: the IB SentenceStore adapter must be usable while a new
// database is still empty. IDBOBJ::Ok() is not an open check during indexing.
#include "common.hxx"
#include "idbobj.hxx"
#include "SentenceStore.hpp"
#include "sgmlnorm.hxx"
#include "StringEmbedding.hpp"

#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "IB SentenceStore bridge regression: " << message << '\n';
        std::exit(1);
    }
}

// Simulates the parent state during first-record ingestion. IB's default
// IDBOBJ::Ok() is false; IDB::Ok() also rejects !IsEmpty().
struct EmptyDatabaseContext : IDBOBJ {
    size_t requests = 0;

    bool Ok() const override { return false; }

    STRING GetPeerContent(const FC& field) override {
        require(field.GetFieldStart() == 123 && field.GetFieldEnd() == 143,
                "unexpected IB field coordinates");
        ++requests;
        return STRING("whole original field");
    }
};

// Exercise the real doctype's bounded read used by vector_raw ingestion.
static void raw_field_extent() {
    const std::string field =
        "[0,0,1,0,0,0,0,0,\n"
        "        0,0,0,0,0,0,0,0,\n"
        "        0,0,0,0,0,0,0,0,\n"
        "        0,0,0,0,0,0,0,0]";
    const std::string prefix = "<DOC><VEC>";
    const char* filename = "raw-vector-extent-regression.xml";
    {
        std::ofstream out(filename, std::ios::binary);
        out << prefix << field << "</VEC>\n</DOC>\n";
        require(bool(out), "write indented raw vector fixture");
    }
    SGMLNORM sgml(nullptr, "SGMLNORM");
    DOCTYPE& doctype = sgml;
    std::vector<char> buffer(field.size() + 1, '\0');
    const INT got = doctype.ReadFile(STRING(filename), buffer.data(), prefix.size(), field.size());
    std::remove(filename);
    require(got == INT(field.size()), "raw vector read must retain the complete field extent");
    const std::string value(buffer.data(), size_t(got));
    require(value.find("</VEC>") == std::string::npos, "raw vector read must not consume closing tags");
    std::vector<float> expected(32, 0.0f);
    expected[2] = 1.0f;
    require(schmate_util::decodeFloat32Vector(value, 32) == expected,
            "multiline raw vectors must remain valid after bounded SGML normalization");
}

int main() {
    raw_field_extent();
    EmptyDatabaseContext db;
    require(!db.Ok(), "test context must represent not-yet-populated IB");

    // This used to throw "Cannot open external sentence-store backend".
    auto source = SentenceStoreFactory::Create("unused-on-IB", &db,
                                                StoreOpenMode::Create);
    require(source != nullptr, "create rejected an empty IB context");
    require(source->backend_id() == "re-Isearch", "wrong source backend");
    require(source->open(StoreOpenMode::ReadOnly),
            "read-only open rejected an empty IB context");

    const OffsetEntry a{123, 0, 0, 0, 8, 20};
    const OffsetEntry b{123, 0, 0, 6, 12, 20};
    require(source->get_source(123, {a, b}) == "whole original field",
            "logical source text differs");
    require(db.requests == 1, "IB source fetched more than once for its chunks");

    bool mixed_rejected = false;
    try {
        OffsetEntry other = b;
        other.span = 21;
        (void)source->get_source(123, {a, other});
    } catch (const std::invalid_argument&) {
        mixed_rejected = true;
    }
    require(mixed_rejected, "mixed IB field spans were not rejected");
    require(db.requests == 1, "mixed IB source must not trigger retrieval");

    std::cout << "IB SentenceStore bridge regression passed\n";
}
