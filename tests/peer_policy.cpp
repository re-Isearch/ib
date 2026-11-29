#include "common.hxx"
#include "registry.hxx"
#include "peerresolver.hxx"
#include "fcache.hxx"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static void require(bool ok, const char *message)
{
  if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

static void writeText(const char *path, const char *data)
{
  FILE *fp = fopen(path, "wb");
  require(fp != NULL, "open PEER policy fixture");
  require(fputs(data, fp) >= 0, "write PEER policy fixture");
  require(fclose(fp) == 0, "close PEER policy fixture");
}

static STRLIST patterns(const char *one, const char *two = nullptr)
{
  STRLIST result;
  if (one) result.AddEntry(one);
  if (two) result.AddEntry(two);
  return result;
}

static void matching()
{
  STRLIST empty;
  require(PeerFieldEligible("ANYTHING", empty, empty), "no policy preserves all fields");

  const STRLIST include = patterns("Root*", "TITLE");
  const STRLIST exclude = patterns("root/private*");
  require(PeerFieldEligible("ROOT/P", include, exclude), "case-insensitive prefix match");
  require(PeerFieldEligible("title", include, exclude), "exact match");
  require(!PeerFieldEligible("SUBTITLE", include, exclude), "exact does not mean suffix");
  require(!PeerFieldEligible("ROOT/private/data", include, exclude), "exclusion wins over inclusion");
  require(!PeerFieldEligible("OTHER", include, exclude), "inclusion narrows the set");
  require(PeerFieldEligible("OTHER", empty, exclude), "exclusions alone preserve other fields");
  require(!PeerFieldEligible("ROOT/PRIVATE", empty, exclude), "exclusions alone block matches");
  require(!PeerFieldEligible("ROOT", patterns("ROOT/"), empty), "prefix without star is exact");
  require(PeerFieldEligible("ROOT/one", patterns("ROOT*"), empty), "prefix wildcard may match empty or nonempty suffix");
  require(PeerFieldEligible("text", patterns("title,text"), empty), "XML comma-delimited text nodes");
  require(PeerFieldEligible("ANY", patterns("*"), patterns("<none>")), "explicitly empty exclusion rule");
  require(PeerFieldEligible("title", patterns("title,text"), empty), "XML comma-delimited first item");
}

static void registry()
{
  const char *base = "peer-policy-base.ini";
  const char *source = "peer-policy-template.ini";
  const char *xml = "peer-policy-template.xml";
  const char *flat = "peer-policy-flattened.ini";
  const char *included = "peer-policy-included.ini";

  writeText(base, "[DbInfo]\nDateLastModified=2026-11-25T11:00:57Z\n"
                  "[PEER]\nIncludeFields=title\nExcludeFields=metadata*\n");
  writeText(source, "[PEER]\nIncludeFields=text,heading*\nExcludeFields=timestamp*\n");
  writeText(xml, "<PEER><IncludeFields>text,heading*</IncludeFields>"
                 "<ExcludeFields>none</ExcludeFields></PEER>\n");
  writeText(included, "[PEER]\nIncludeFields=title\n"
                      "#include \"peer-policy-template.ini\"\n");

  REGISTRY defaults("tests");
  require(defaults.ProfileAddFromFile(source) > 0, "load default template");
  require(defaults.ProfileAddFromFile(base) > 0, "load local override");
  require(defaults.ProfileGetString("PEER","IncludeFields") == "title",
          "later local value overrides defaults");

  REGISTRY overrideConfig("tests");
  require(overrideConfig.ProfileAddFromFile(base) > 0, "load base registry");
  require(overrideConfig.ProfileAddFromFile(source) > 0, "load overriding template");
  STRLIST includedFields, excludedFields;
  overrideConfig.ProfileGetString("PEER","IncludeFields",&includedFields);
  overrideConfig.ProfileGetString("PEER","ExcludeFields",&excludedFields);
  require(PeerFieldEligible("heading1",includedFields,excludedFields),
          "later template replaces include list");
  require(!PeerFieldEligible("title",includedFields,excludedFields),
          "previous include list does not accumulate");
  require(PeerFieldEligible("metadata",includedFields,excludedFields) == false,
          "old included-list rules do not accidentally select unlisted fields");
  require(overrideConfig.ProfileGetString("DbInfo","DateLastModified") ==
          "2026-11-25T11:00:57Z", "materializing a recipe preserves timestamp");

  FILE *fp = fopen(flat, "wb");
  require(fp != NULL, "create flattened config");
  overrideConfig.Write(fp);
  require(fclose(fp) == 0, "finish flattened config");
  REGISTRY reloaded("tests");
  require(reloaded.ProfileAddFromFile(flat) > 0, "reopen materialized INI");
  require(reloaded.ProfileGetString("DbInfo","DateLastModified") ==
          "2026-11-25T11:00:57Z", "timestamp survives registry write");
  STRLIST rereadIncludes, rereadExcludes;
  reloaded.ProfileGetString("PEER","IncludeFields",&rereadIncludes);
  reloaded.ProfileGetString("PEER","ExcludeFields",&rereadExcludes);
  require(PeerFieldEligible("heading2",rereadIncludes,rereadExcludes),
          "flattened policy is self-contained");

  REGISTRY directive("tests");
  require(directive.ProfileAddFromFile(included) > 0, "existing #include loads");
  require(directive.ProfileGetString("PEER","ExcludeFields") == "timestamp*",
          "end include overrides local settings");

  REGISTRY xmlRegistry("tests");
  require(xmlRegistry.ProfileAddFromFile(xml) > 0, "XML import returns parsed count");
  STRLIST xmlIncludes, xmlExcludes;
  xmlRegistry.ProfileGetString("PEER","IncludeFields",&xmlIncludes);
  xmlRegistry.ProfileGetString("PEER","ExcludeFields",&xmlExcludes);
  require(PeerFieldEligible("text",xmlIncludes,xmlExcludes),
          "XML imported PEER includes work");
  require(!PeerFieldEligible("title",xmlIncludes,xmlExcludes),
          "XML imported PEER includes restrict other fields");

  // XML's AddData appends. Round-trip the isolated XML template through INI
  // before applying it so its keys replace previous INI keys.
  FILE *stream = tmpfile();
  require(stream != NULL, "create XML normalization stream");
  xmlRegistry.Write(stream);
  rewind(stream);
  REGISTRY withXmlOverride("tests");
  require(withXmlOverride.ProfileAddFromFile(base) > 0, "load base before XML overlay");
  require(withXmlOverride.ProfileAddFromFile(stream) > 0, "apply normalized XML overlay");
  fclose(stream);
  STRLIST normIncludes, normExcludes;
  withXmlOverride.ProfileGetString("PEER","IncludeFields",&normIncludes);
  withXmlOverride.ProfileGetString("PEER","ExcludeFields",&normExcludes);
  require(PeerFieldEligible("heading0",normIncludes,normExcludes),
          "XML overlay replaces the old include list");
  require(!PeerFieldEligible("title",normIncludes,normExcludes),
          "XML overlay no longer inherits the old include list");
  require(PeerFieldEligible("timestamp",patterns("*"),normExcludes),
          "XML overlay clears an old exclusion");
  
  std::remove(base);
  std::remove(source);
  std::remove(xml);
  std::remove(flat);
  std::remove(included);
}

int main()
{
  matching();
  registry();
  std::cout << "PEER field eligibility, INI precedence, include and XML import passed\n";
  return 0;
}
