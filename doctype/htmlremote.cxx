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
      const STRING path(FileRecord.GetPath());
      const auto root = ib_mirror::root_from_path(
        std::string_view(path.c_str(), path.GetLength()));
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
  STRINGINDEX root_len = DocumentRoot.GetLength();

  StringBuffer->Clear(); // Clear the buffer
  // Get the fullpath of the record
  if (root_len || OnlyRemote == false)
    {
      if (GetResourcePath(ResultRecord, &Path) == false)
	{
//	  message_log (LOG_DEBUG, "URL: No Resource Path defined");
	  return false;
	}
    }
  if (root_len)
    {
	  // Is the document in the WWW tree?
	  message_log (LOG_DEBUG, "Looking for %s (ROOT) in %s", DocumentRoot.c_str(), Path.c_str());
	  if (Path.SubString(1, root_len) ==  DocumentRoot)
	    {
	      Path.EraseBefore(root_len + 1 + (Path.GetChr(root_len+1) == '/' ? 1 : 0));
	      const auto url = ib_mirror::http_url_from_path(
	        std::string_view(Path.c_str(), Path.GetLength()));
	      if (!url.empty())
	        Path = STRING(url.data(), url.size());
	      else
	        {
	          // Retain the original non-web URL handling.
	          STRINGINDEX x = Path.Search("/");
	          if (x <= 3 || ib_mirror::web_component(
	                std::string_view(Path.c_str(), x - 1)))
	            return false; // Bad Mirror
	          Path.Insert(x, ":/");
	          if ((x = Path.Search("_", x+1)) != 0 && isdigit(Path.GetChr(x+1)))
	            Path.SetChr(x, ':');
	        }

	      // Default page names.
	      size_t trim;
	      if (Path.Right(trim = 9) == "/_._.html" ||
	          Path.Right(trim = 11) == "/index.html")
	        Path.EraseAfter(Path.GetLength() - trim);
	      *StringBuffer = Path;
	      return true;
	  }
    }
  *StringBuffer << "file://" << Path;
  return true;
}


HTMLREMOTE::~HTMLREMOTE()
{
}

