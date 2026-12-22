// Regression: the IB SentenceStore adapter must be usable while a new
// database is still empty. IDBOBJ::Ok() is not an open check during indexing.
#include "common.hxx"
#include "idbobj.hxx"
#include "SentenceStore.hpp"

#include <cstdlib>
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

int main() {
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
