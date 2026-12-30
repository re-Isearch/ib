// Exercise the actual HARE writer/manifest reader and public inspector.
// No GGUF, numerical search, IB database or historical fixture bytes.
#include "common.hxx"
#include "idbobj.hxx"
#include "dfdt.hxx"
#include "hnswlib/hare/hare_manifest.h"
#include "hnswlib/hare/hare_queue_contract.h"
#include "HnswConfig.hpp"
#include "OffsetFile.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" int _Ihare_main(int,char**);

namespace {
namespace fs=std::filesystem;
using namespace hnswlib;
using namespace hnswlib::hare;

void require(bool ok,const char* why) {
    if (!ok) throw std::runtime_error(why);
}
struct TempDir {
    fs::path path;
    TempDir() {
        auto tmp=(fs::temp_directory_path()/"ib-ihare-XXXXXX").string();
        if (!::mkdtemp(tmp.data())) throw std::runtime_error("mkdtemp");
        path=tmp;
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path,ec); }
};
std::string contents(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    require(bool(in),"cannot read fixture");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
struct Result {
    int status;
    std::string output;
    std::string errors;
};
Result run(std::vector<std::string> args) {
    args.insert(args.begin(),"Ihare");
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    std::ostringstream out,err;
    auto* previous_out=std::cout.rdbuf(out.rdbuf());
    auto* previous_err=std::cerr.rdbuf(err.rdbuf());
    struct Restore {
        std::streambuf* out;
        std::streambuf* err;
        ~Restore() { std::cout.rdbuf(out); std::cerr.rdbuf(err); }
    } restore{previous_out,previous_err};
    const int status=_Ihare_main(static_cast<int>(args.size()),argv.data());
    return {status,out.str(),err.str()};
}
bool includes(const Result& result,const char* text) {
    return result.output.find(text)!=std::string::npos;
}
void audit() {
    const TempDir tmp;
    const auto root=tmp.path/"TEST.006.hare";
    fs::create_directory(root);
    const ManifestStore store(root);
    constexpr IndexSpec spec{32,6,42};
    store.initialize(spec);
    HnswConfig cfg;
    cfg.M=0;
    cfg.set_metric(Metric::L2);
    cfg.model_name="fixture-model";
    cfg.hare.residual=HareResidual::R6;
    cfg.hare.seed=42;
    cfg.default_k=2;
    require(cfg.save_to_file((root/"config.bin").string()),"config save");
    const auto config_bytes=contents(root/"config.bin");

    std::vector<float> vectors(2*spec.dimension,0.125f);
    const OffsetEntry offset{59,0,0,0,16,80};
    const auto numeric=std::make_shared<const MemoryIndex>(spec,vectors);
    BoundSegment segment(numeric,{offset,offset},{0,1});
    const auto manifest=store.publish_append("seg-fixture",segment);
    require(manifest.generation==2 && manifest.entries.size()==1,"fixture publication");
    const auto manifest_bytes=contents(root/"active.hman");
    const auto source_lock=root/hnswlib::hare::detail::source_lock_name;
    require(!fs::exists(source_lock),"unexpected fixture source lock");

    // A summary cannot require numerical payload, OBN, or the database.
    const auto payload=root/"seg-fixture"/"vectors.hare";
    fs::rename(payload,root/"removed-payload");
    auto result=run({root.string()});
    require(result.status==0 && includes(result,"Generation: 2") &&
            includes(result,"Dimension: 32") &&
            includes(result,"Model identifier: fixture-model") &&
            includes(result,"Encoded payload per row: 44 bytes") &&
            includes(result,"Physical committed rows: 2") &&
            includes(result,"seg-fixture rows=2"),
            "manifest-only inspection failed");
    // The metadata visitor binds the companion to the manifest's saved
    // checksum. It deliberately does not open the numerical file.
    result=run({root.string(),"--audit-metadata"});
    require(result.status==0 && includes(result,"2 rows checked"),
            "metadata audit unexpectedly opened numerical payload");
    fs::rename(root/"removed-payload",payload);

    const auto metadata=root/"seg-fixture"/"offsets.hoff";
    const auto metadata_bytes=contents(metadata);
    fs::rename(metadata,root/"removed-metadata");
    require(run({root.string(),"--audit-metadata"}).status==1,
            "audit accepted missing offset companion");
    fs::rename(root/"removed-metadata",metadata);
    {
        auto damaged=metadata_bytes;
        damaged.back() ^= 1;
        std::ofstream out(metadata,std::ios::binary|std::ios::trunc);
        out.write(damaged.data(),static_cast<std::streamsize>(damaged.size()));
    }
    require(run({root.string(),"--audit-metadata"}).status==1,
            "audit accepted damaged offset companion");
    {
        std::ofstream out(metadata,std::ios::binary|std::ios::trunc);
        out.write(metadata_bytes.data(),static_cast<std::streamsize>(metadata_bytes.size()));
    }
    require(!fs::exists(source_lock),"inspection created a source lock");
    require(contents(root/"active.hman")==manifest_bytes &&
            contents(root/"config.bin")==config_bytes,"metadata inspection wrote files");

    result=run({root.string()+"/","--header-only"});
    require(result.status==0 && includes(result,"Active segments: 1") &&
            !includes(result,"segment[0]"),"header-only or trailing slash failed");
    result=run({root.string(),"--audit-metadata"});
    require(result.status==0 && includes(result,"2 rows checked"),"metadata audit failed");
    require(run({root.string(),"--header-only","--sources"}).status==2,
            "incompatible options accepted");
    require(run({root.string(),"--sources"}).status==1,
            "missing OBN accepted for explicit source listing");

    // Populated slots may share one logical field. This listing does not
    // require the actual database, an embedding model, or a visibility mask.
    const auto obn=tmp.path/"TEST.006.obn";
    {
        OffsetFile offsets(obn.string(),2);
        offsets.set(0,offset);
        offsets.set(1,offset);
        offsets.sync();
    }
    const auto offset_bytes=contents(obn);
    result=run({root.string(),"--sources"});
    require(result.status==0 &&
            includes(result,"Entries: 2, logical sources (SID,span): 1") &&
            includes(result,"sid=59 span=80 chunks=2 first-label=0"),
            "OBN source grouping failed");
    require(contents(obn)==offset_bytes,"source inspection modified OBN");

    hnswlib::hare::detail::SourceStateLock::initialize_append_only(root);
    const auto lock_bytes=contents(source_lock);
    result=run({root.string()});
    require(result.status==0 && includes(result,"Source policy: append-only") &&
            contents(source_lock)==lock_bytes,"append-only policy inspection");
    // Pending artifacts are only observed names, not added to row counts.
    { std::ofstream out(root/".hare-pending-seg-dq-fixture"); out.put('x'); }
    result=run({root.string()});
    require(result.status==0 && includes(result,"Observed pending queue artifacts: 1") &&
            includes(result,"Physical committed rows: 2"),"pending artifact count");

    cfg.hare.seed=43;
    require(cfg.save_to_file((root/"config.bin").string()),"mismatch fixture");
    require(run({root.string()}).status==1,"codec mismatch accepted");
    fs::remove(root/"config.bin");
    result=run({root.string()});
    require(result.status==0 && includes(result,"not recorded (legacy root"),
            "legacy model identity invented");
    { std::ofstream out(root/"active.hman",std::ios::binary|std::ios::trunc); out.put('x'); }
    require(run({root.string()}).status==1 && contents(root/"active.hman")=="x",
            "damaged manifest accepted or overwritten");
}
// Exercise the actual IB field cleanup bridge without a model or DB.
struct RebuildContext final : IDBOBJ {
    STRING stem;
    explicit RebuildContext(const std::string& path) : stem(path.c_str()) {}
    STRING ComposeDbFn(INT n) const override {
        STRING result;
        result.form("%s.%03d",stem.c_str(),static_cast<int>(n));
        return result;
    }
    STRING ComposeDbFn(const CHR* ext) const override { return stem+ext; }
};

void audit_rebuild() {
    const TempDir tmp;
    RebuildContext db((tmp.path/"TEST").string());
    const auto base=tmp.path/"TEST.006";
    const auto root=fs::path(base.string()+".hare");
    const auto offsets=fs::path(base.string()+".obn");
    DFDT fields;
    DFD field;
    field.SetFieldName("PASSAGE");
    field.SetFieldType(FIELDTYPE(FIELDTYPE::db_hnsw));
    field.SetFileNumber(6);
    fields.FastAddEntry(field);
    require(fields.GetTotalEntries()==1,"field fixture missing");

    // Refuse an invalid root without dropping the field or sidecar.
    fs::create_directory(root);
    { std::ofstream out(base); out<<"field"; }
    { std::ofstream out(offsets); out<<"offsets"; }
    require(!fields.KillAll(&db) && fields.GetTotalEntries()==1 &&
            contents(base)=="field" && contents(offsets)=="offsets",
            "failed retirement deleted IB field or lost identity");

    // Reproduce an interrupted old KillAll: bare field file is absent,
    // but the manifest and OBN still exist. Retirement must still run.
    fs::remove(root);
    fs::create_directory(root);
    ManifestStore(root).initialize(IndexSpec{32,6,42});
    fs::remove(base);
    require(fields.KillAll(&db) && fields.GetTotalEntries()==0 &&
            !fs::exists(root) && !fs::exists(offsets),
            "rebuild left HARE artifacts when field file was missing");
}
} // namespace

int main() {
    try {
        audit();
        audit_rebuild();
        std::cout<<"Ihare: read-only metadata, source grouping and corruption regressions passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<"Ihare test: "<<e.what()<<'\n';
        return 1;
    }
}
