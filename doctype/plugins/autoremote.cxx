/*@@@ re-Isearch Doctype Plugin @@@*/

#define CPPHTTPLIB_OPENSSL_SUPPORT


/*@@@
File:           autoremote.cxx
Version:        1.00
Description:    Plugin AUTOREMOTE to index http/https/ipfs files 
Author:         Edward Zimmermann
Comments:       May need a newer version of OpenSSL library than often shipped with the O/S.

		This plugin uses BOTH std::string and STRING classes. The later to interop with
		the httplib.h (cpp-httplib) which depends upon it.

		This code uses cpp-httplib
		https://github.com/yhirose/cpp-httplib.git

                The default ipfs_gateway should be configured below.
		
		Gateways used the translation: protocol://X -> gateway/protocol/X
		e.g. ipfs://QmXoypizjW3WknFiJnKLwHCnL72vedxjQkDDP1mXWo6uco/wiki
		maps to https://ipfs.io/ipfs/QmXoypizjW3WknFiJnKLwHCnL72vedxjQkDDP1mXWo6uco/wiki
		where https://ipfs.io/ is the defined IPFS gateway.

		btfs://QmSnAFu4to9G6VpKSzsc7cQ7cg9TMQYVLbsgsowaPWgxkB

input
   |
   +-- local path ----------------------+
   |                                    |
   +-- URL / IPFS / remote              |
          |                             |
       AUTOREMOTE                       |
          | fetch/materialize           |
          +-----------------------------+
                        |
                 explicit doctype?
                   /          \
                 yes           no
                  |             |
             chosen parser   AUTODETECT
                                |
                           chosen parser
                                |
                              index

@@@*/


#include "common.hxx"
#include "mirror_path.hxx"
#include "record.hxx"
#include "doc_conf.hxx"
#include "autodetect.hxx"
#include "mirror_http.hxx"
#include "mirror_file.hxx"

#include <iostream>

#include <string>
#include <algorithm>
#include <cctype>
#include <functional>


// Configuration secion
static const char *ipfs_gateway = ib_mirror::default_gateway("ipfs");
static const char *btfs_gateway = ib_mirror::default_gateway("btfs");
static const char *efs_gateway  = ib_mirror::default_gateway("efs");
// End configuration section


//using namespace std;
//
//
//
// This is the start of development for a DOCTYPE plug-in called
// AUTOREMOTE
//
// It is like AUTODETECT except it handles both local file paths as
// well as URLs, passing the object then to AUTODETECT
//
//
//
static const STRING ThisDoctype    ("AUTOREMOTE");
static const STRING GatewaySection ("Gateways");
static const STRING RootSection    ("BASE");

static const char *myDescription = "Automatic Remote/Local file indexing Plugin (AUTODETECT)";

static const char *dir_extension = ".url";



class  IBDOC_AUTOREMOTE: public AUTODETECT {
public:
   IBDOC_AUTOREMOTE(PIDBOBJ DbParent, const STRING& Name) : AUTODETECT(DbParent, Name) {
      DocumentRoot = DOCTYPE::Getoption(RootSection, NulString);

      if (Db) {
	if (DocumentRoot.IsEmpty()) {
	  DocumentRoot = Db->ComposeDbFn( dir_extension );
          Db->ProfileWriteString(Doctype, RootSection, DocumentRoot);
	  message_log (LOG_INFO, "Setting crawl base to \"%s\"", DocumentRoot.c_str());
	}
	DocumentRoot = ExpandFileSpec(DocumentRoot);
	Db->SetMirrorBaseDirectory(DocumentRoot);

	IPFS_gateway = DbParent->ProfileGetString(GatewaySection, "IPFS");
	if (IPFS_gateway.IsEmpty()) {
	  IPFS_gateway = ipfs_gateway;
	  message_log (LOG_DEBUG, "Setting IPFS default gateway to \"%s\"", ipfs_gateway);
	  Db->ProfileWriteString(GatewaySection, "IPFS", IPFS_gateway);
	}
	BTFS_gateway = DbParent->ProfileGetString(GatewaySection, "BTFS");
        if (BTFS_gateway.IsEmpty()) {
          BTFS_gateway = btfs_gateway;
          message_log (LOG_DEBUG, "Setting BTFS default gateway to \"%s\"", btfs_gateway);
          Db->ProfileWriteString(GatewaySection, "BTFS", BTFS_gateway);
        }
        EFS_gateway = DbParent->ProfileGetString(GatewaySection, "EFS");
        if (EFS_gateway.IsEmpty()) {
          EFS_gateway = efs_gateway;
          message_log (LOG_DEBUG, "Setting EFS default gateway to \"%s\"", efs_gateway);
          Db->ProfileWriteString(GatewaySection, "EFS", EFS_gateway);
        }

	CA_CERT_FILE =  DOCTYPE::Getoption("CERT", NulString);
      } else {
	// Set defaults
	IPFS_gateway = ipfs_gateway;
	BTFS_gateway = btfs_gateway;
	EFS_gateway  = efs_gateway;
      }

     desc.form("%s\nThis allows one to index remote URLs such as https://www.exodao.net/\n\n\
Index time Options:\n\
CERT\t// Specifies the path to the ca_cert_file should it be used\n\
%s\t// Specifies the crawl base of the fetched URL tree (root) files are downloaded into\n\
\tBASE/<protocol>/.ib-mirror-v2/..  (legacy paths remain readable). This can also be specified in the doctype.ini as BASE=dir in the\n\
\t[General] section. Once set and used it should never be changed as the search depends upon\n\
\tthe layout to reconstruct the URLs.\n\
NOTE: if not set it uses <db>%s/ and sets the %s accordingly.\n\n\
In the [%s] sections one needs to define the gateways for the non http/https protocols (such\n\
as IPFS, BTFS and EFS) to access data via http/https.\n\
NOTE: For remote file://host/path it assumes AFS under /afs/host/path",
    myDescription,  RootSection.c_str(), dir_extension,  RootSection.c_str(),
    GatewaySection.c_str());

   };

   const char *Description(PSTRLIST List) const {
      if (List) {
        if ( List->IsEmpty() && !(Doctype ^= ThisDoctype))
	  List->AddEntry(Doctype);
	  List->AddEntry (ThisDoctype);
	  DOCTYPE::Description(List);
      }
      return desc.c_str();
   }


//  DOCTYPE can be FOO:AUTOREMOTE
   void ParseRecords(const RECORD& FileRecord) {
     const char DocDefine = ':'; // See dtreg.cxx
     // const STRING s (FileRecord.GetFileName());
     STRING s (FileRecord.GetFullFileName());
     STRING doctype;
     FileRecord.GetDocumentType(&doctype);
     STRINGINDEX  i = doctype.SearchReverse(DocDefine);
     if (i) doctype.EraseAfter(i-1);
     if (ThisDoctype == doctype)
	doctype = "AUTODETECT"; // Pass it on

     RECORD newRecord (FileRecord);
     newRecord.SetDocumentType(doctype);

     if (s.Search("://") == 0) {
	// Not URL so local
	Db->ParseRecords(newRecord);
	return;
     }

     // Parse, fetch and queue the canonical resource.
     if (fetch(s.c_str(), newRecord))
       {
         // Got it
	 Db->ParseRecords(newRecord);
       }
     }

   ~ IBDOC_AUTOREMOTE() { }
private:
   bool          fetch(const char *url, RECORD& record);

   STRING        DocumentRoot;
   STRING        IPFS_gateway; // the IPFS Gateway
   STRING        BTFS_gateway; // the BTFS Gateway
   STRING        EFS_gateway; // ExoDAO file system gateway
   STRING        CA_CERT_FILE;
   STRING        desc; // the description

};


static const char *metatags[] = {
  "Content-Type", 	// 0
  "Digest", 		// 1
  "ETag",		// 2
  "Expires",		// 3
  "Date",		// 4
  "Last-Modified",	// 5
  "Content-Language",   // 6
   NULL
} ;


// Note IPFS keys can be long as
// Qme7ss3ARVgxv6rXqVPiiikMJ8u2NLgimgszg13pYriDKEoiu


bool IBDOC_AUTOREMOTE::fetch(const char *url, RECORD& record)
{
  const auto resource = ib_mirror::parse_url(url);
  if (!resource)
    {
      message_log(LOG_ERROR, "AUTOREMOTE: invalid or unsupported URL");
      return false;
    }
  const auto& u = *resource;
  if (u.scheme == "file")
    {
      // Preserve direct local and historical AFS access; these are not mirrors.
      if (!u.query.empty()) return false;
      if (u.host.empty() || ib_mirror::lower_ascii(u.host) == "localhost")
        { record.SetFullFileName(u.path.c_str()); return true; }
      if (Exists("/afs"))
        {
          STRING path("/afs/");
          path << u.host.c_str() << u.path.c_str();
          record.SetFullFileName(path);
          return true;
        }
      return false;
    }

  auto transport = resource;
  const bool gateway = ib_mirror::gateway_scheme(u.scheme);
  if (gateway)
    {
      const STRING& endpoint = u.scheme == "btfs" ? BTFS_gateway :
                               u.scheme == "efs" ? EFS_gateway : IPFS_gateway;
      // IPNS uses the IPFS gateway, not EFS. Mirror identity is the
      // original protocol and resource, never the gateway's HTTP URL.
      transport = ib_mirror::gateway_url(u, endpoint.c_str());
    }
  if (!transport || !ib_mirror::web_scheme(transport->scheme))
    {
      message_log(LOG_ERROR, "AUTOREMOTE: no supported gateway for %s", u.scheme.c_str());
      return false;
    }

  const std::string base = DocumentRoot.c_str();
  const auto output = ib_mirror::local_path(base, ib_mirror::mirror_path(u));
  if (!ib_mirror::contained_path(base, output))
    {
      message_log(LOG_ERROR, "AUTOREMOTE: unsafe mirror filename");
      return false;
    }
  const bool immutable = gateway && u.scheme != "ipns";
  // Retain the traditional key for a bare immutable identifier; distinct
  // paths and queries must have their own index identities.
  const bool bare = immutable && u.path.empty() && u.query.empty() && u.port.empty();
  if (bare && record.GetKey().IsEmpty() && u.host.size() <= DocumentKeySize)
    {
      const STRING key(u.host.c_str());
      if (!Db || !Db->MdtLookupKey(key))
        record.SetKey(key);
      else
        {
          RESULT previous;
          if (Db->KeyLookup(key, &previous))
            {
              const STRING name = previous.GetFullFileName();
              const auto relative = ib_mirror::relative_to_root(name.c_str(), base);
              const auto previous_url = ib_mirror::parse_url(ib_mirror::url_from_path(relative));
              if (previous_url && previous_url->canonical() == u.canonical())
                record.SetKey(key);
            }
        }
    }
  if (immutable && FileExists(output.c_str()))
    {
      if (Db && !record.GetKey().IsEmpty())
        {
          RESULT previous;
          if (Db->KeyLookup(record.GetKey(), &previous) &&
              previous.GetFullFileName() == output.c_str()) return false;
        }
      record.SetFullFileName(output.c_str());
      return true;
    }

  if (!MkDirs(output.c_str(), 0777) || !ib_mirror::contained_path(base, output))
    {
      message_log(LOG_ERROR|LOG_ERRNO, "AUTOREMOTE: could not create mirror directories");
      return false;
    }
  std::string error;
  auto response = ib_mirror::fetch_http(*transport, error, CA_CERT_FILE.c_str(),
                                        !CA_CERT_FILE.IsEmpty());
  if (!response)
    {
      message_log(LOG_ERROR, "AUTOREMOTE: %s", error.c_str());
      return false;
    }
  // Binary-safe replacement, not append (no extra newline; no partial or
  // error response committed as a successful cached document).
  ib_mirror::CacheFile file(base, output);
  if (!file.get() ||
      std::fwrite(response->body.data(), 1, response->body.size(), file.get()) != response->body.size() ||
      !file.commit())
    {
      message_log(LOG_ERROR|LOG_ERRNO, "AUTOREMOTE: could not write mirror document");
      return false;
    }
  record.SetFullFileName(output.c_str());
  for (size_t i = 0; metatags[i]; ++i)
    {
      const auto meta = response->get_header_value(metatags[i]);
      if (meta.empty()) continue;
      const STRING value(meta.c_str());
      switch (i)
        {
        case 6: record.SetLanguage(value); break;
        case 5: record.SetDateModified(value); break;
        case 4: record.SetDate(value); break;
        case 3: record.SetDateExpires(value); break;
        case 2:
          if (record.GetKey().IsEmpty() && Db && value.GetLength() <= DocumentKeySize &&
              Db->MdtLookupKey(value) == 0) record.SetKey(value);
          break;
        }
    }
  return true;
}


// Stubs for dynamic loading
extern "C" {
  IBDOC_AUTOREMOTE *  __plugin_autoremote_create (IDBOBJ * parent, const STRING& Name)
  {
    return new IBDOC_AUTOREMOTE (parent, Name);
  }
  int          __plugin_autoremote_id  (void) { return DoctypeDefVersion; }
  const char * __plugin_autoremote_query (void) { return myDescription; }
}


