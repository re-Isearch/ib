/*-@@@
File:           htmlhead.cxx
Version:        1.0
Description:    Class HTMLREMOTE - HTML documents, <HEAD> only
Author:         Nassib Nassar <nassar@etymon.com>
@@@*/

#pragma ident  "%Z%%Y%%M%  %I% %G% %U% BSN"

#define MAX_TOKEN_LENGTH 65536

//#include <stdio.h>
//#include <ctype.h>
//#include <string.h>
//#include <iostream.h>
#include "isearch.hxx"
#include "htmlremote.hxx"
#include "doc_conf.hxx"
#include "mirror_path.hxx"

HTMLREMOTE::HTMLREMOTE(PIDBOBJ DbParent, const STRING& Name):HTMLHEAD(DbParent, Name)
{
  DocumentRoot = DOCTYPE::Getoption("BASE", NulString);
}

const char *HTMLREMOTE::Description(PSTRLIST List) const
{
  List->AddEntry (Doctype);
  HTMLHEAD::Description(List);

  return "\
HyperText Markup Language (W3C HTML) Documents\n\
  Search time Options:\n\
    BASE // Specifies the base of the HTML tree (root)\n\
    This can also be specified in the doctype.ini as BASE=dir\n\
    in the [General] section.";
}

void HTMLREMOTE::ParseRecords(const RECORD& FileRecord)
{
  // If the document root has not been defined in the INI we
  // define it here...
  if (DocumentRoot.IsEmpty())
    {
      const STRING path(FileRecord.GetPath()), full(FileRecord.GetFullFileName());
      const auto root = ib_mirror::root_from_record(
        std::string_view(path.c_str(), path.GetLength()),
        std::string_view(full.c_str(), full.GetLength()));
      if (!root.empty())
        {
          DocumentRoot = STRING(root.data(), root.size());
          Db->ProfileWriteString(Doctype, "BASE", DocumentRoot);
        }
    }
  DOCTYPE::ParseRecords(FileRecord);
}

bool HTMLREMOTE::URL(const RESULT& ResultRecord, PSTRING StringBuffer, bool OnlyRemote) const
{
  STRING Path;
  StringBuffer->Clear();
  if (!GetResourcePath(ResultRecord, &Path)) return false;
  const auto relative = ib_mirror::relative_to_root(
    std::string_view(Path.c_str(), Path.GetLength()),
    std::string_view(DocumentRoot.c_str(), DocumentRoot.GetLength()));
  if (!relative.empty())
    {
      const auto url = ib_mirror::url_from_path(relative, false, false);
      if (url.empty()) return false;
      *StringBuffer = STRING(url.data(), url.size());
      return true;
    }
  if (OnlyRemote) return false;
  *StringBuffer << "file://" << Path;
  return true;
}


HTMLREMOTE::~HTMLREMOTE()
{
}

