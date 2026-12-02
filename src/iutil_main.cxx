/* Copyright (c) 2020-21 Project re-Isearch and its contributors: See CONTRIBUTORS.
It is made available and licensed under the Apache 2.0 license: see LICENSE */
/*
Description:   Command-line utility for Isearch databases
*/

#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <ctype.h>
#include <string.h>
#include <iostream>
#include <iomanip>
#include <string>
#include <vector>
#include <sys/stat.h>
#ifndef _WIN32
#include <fcntl.h>
#else
#include <process.h>
#endif
#include "common.hxx"
#include "vidb.hxx"
#include "record.hxx"
#include "strlist.hxx"
#include "dtreg.hxx"
#include "thesaurus.hxx"
#if defined(_MSDOS) || defined(_WIN32)
# include <direct.h>
#endif
#include "registry.hxx"
#include "peerresolver.hxx"


#include "io.hxx"

// Templates are recipes, not live dependencies. Applying one materializes the
// effective registry into <database>.ini; normal indexing continues unchanged.
static STRING FindManagedProfile(const STRING& requested)
{
  STRING name(requested);
  if (requested == "cirrus-wikipedia")
    name = "peer-cirrus-wikipedia.ini";
  else if (requested == "patents")
    name = "peer-uspat-greenbook.ini";

  if (FileExists(name)) return name;
  STRING path = ResolveConfigPath(name);
  if (FileExists(path)) return path;
  path = STRING("conf/") + name;
  if (FileExists(path)) return path;
  path = STRING("../conf/") + name; // Running Iutil from a CMake build dir
  if (FileExists(path)) return path;
  // Also resolve relative to the executable, not just the caller's cwd.
  // The default CMake install places templates beside lib/ib libraries.
  const STRING executable = FindExecutable();
  if (!executable.IsEmpty())
    {
      const STRING directory = RemoveFileName(executable);
      path = directory + STRING("/../lib/ib/conf/") + name;
      if (FileExists(path)) return path;
      path = directory + STRING("/../lib64/ib/conf/") + name;
      if (FileExists(path)) return path;
      path = directory + STRING("/../conf/") + name;
      if (FileExists(path)) return path;
    }
  return NulString;
}

// An explicit policy can be intentionally narrow, so warn on individual
// unmatched inclusion patterns rather than an arbitrary coverage percentage.
// Reuse the resolver's actual exact/prefix/case-insensitive match semantics.
static void WarnUnmatchedPeerIncludes(const STRLIST& includes,
                                      const std::vector<STRING>& fieldNames)
{
  if (fieldNames.empty() || includes.IsEmpty()) return;

  STRLIST noExclusions;
  std::vector<std::string> unmatched;
  size_t checked = 0;
  for (const STRLIST *p = includes.Next(); p != &includes; p = p->Next())
    {
      // INI lists are normally split by REGISTRY. XML imports can contain
      // comma-delimited text; handle either representation the same way.
      const std::string value(p->Value().c_str());
      size_t from = 0;
      while (from <= value.size())
        {
          const size_t comma = value.find(',', from);
          std::string token = value.substr(from, comma - from);
          const size_t first = token.find_first_not_of(" \t\r\n");
          if (first != std::string::npos)
            {
              const size_t last = token.find_last_not_of(" \t\r\n");
              token = token.substr(first, last - first + 1);
              STRLIST single;
              single.AddEntry(token.c_str());
              ++checked;
              bool matched = false;
              for (const STRING& name : fieldNames)
                if (PeerFieldEligible(name, single, noExclusions))
                  {
                    matched = true;
                    break;
                  }
              if (!matched) unmatched.push_back(token);
            }
          if (comma == std::string::npos) break;
          from = comma + 1;
        }
    }

  if (!unmatched.empty())
    {
      cerr << "Iutil [Warn]: " << unmatched.size() << "/" << checked
           << " PEER inclusion patterns match no DFDT fields: ";
      for (size_t i = 0; i < unmatched.size(); ++i)
        cerr << (i ? ", " : "") << unmatched[i];
      cerr << endl
           << "Iutil [Warn]: This PEER policy may not suit the index. "
              "Review inclusion patterns and -show-peer." << endl;
    }
}

static int ApplyManagedProfile(const STRING& ini, const STRING& requested,
                               bool defaults, const std::vector<STRING>& fieldNames)
{
  const STRING source = FindManagedProfile(requested);
  if (source.IsEmpty())
    {
      message_log(LOG_ERROR, "Template '%s' not found (try an explicit path)", requested.c_str());
      return 1;
    }
  if (!FileExists(ini))
    {
      message_log(LOG_ERROR, "Database configuration '%s' does not exist", ini.c_str());
      return 1;
    }

  // Normalize input first. The XML importer appends repeated elements,
  // whereas INI overrides replace entries. Round-tripping just the template
  // through INI ensures identical precedence for both input formats.
  REGISTRY recipe("Iutil recipe");
  if (!recipe.ProfileAddFromFile(source))
    {
      message_log(LOG_ERROR, "Template '%s' is empty or invalid", source.c_str());
      return 1;
    }
  FILE *recipeStream = tmpfile();
  if (!recipeStream)
    {
      message_log(LOG_ERRNO, "Cannot stage template '%s'", source.c_str());
      return 1;
    }
  recipe.Write(recipeStream);
  if (fflush(recipeStream) != 0)
    {
      fclose(recipeStream);
      return 1;
    }

  REGISTRY merged("Iutil");
  const auto applyRecipe = [&]() -> bool
    {
      rewind(recipeStream);
      return merged.ProfileAddFromFile(recipeStream) != 0;
    };
  if (defaults && !applyRecipe())
    {
      fclose(recipeStream);
      return 1;
    }
  if (!merged.ProfileAddFromFile(ini))
    {
      fclose(recipeStream);
      message_log(LOG_ERROR, "Cannot read database configuration '%s'", ini.c_str());
      return 1;
    }
  if (!defaults && !applyRecipe())
    {
      fclose(recipeStream);
      return 1;
    }
  fclose(recipeStream);

  // Stage a full replacement before touching the original; the registry
  // intentionally expands includes and always serializes INI.
  std::string temp = std::string(ini.c_str()) + ".iutil.XXXXXX";
  FILE *fp = NULL;
#ifndef _WIN32
  int fd = mkstemp(&temp[0]);
  if (fd >= 0)
    {
      struct stat original;
      if (stat(ini.c_str(), &original) == 0)
        fchmod(fd, original.st_mode & 0777);
      fp = fdopen(fd, "wb");
      if (!fp) close(fd);
    }
#else
  temp = std::string(ini.c_str()) + ".iutil.tmp";
  fp = fopen(temp.c_str(), "wb");
#endif
  if (!fp)
    {
      message_log(LOG_ERRNO, "Cannot stage configuration update for '%s'", ini.c_str());
      return 1;
    }

  merged.Write(fp);
  bool wrote = ferror(fp) == 0;
  if (fflush(fp) != 0) wrote = false;
  if (fclose(fp) != 0) wrote = false;
  if (!wrote)
    {
      remove(temp.c_str());
      message_log(LOG_ERROR, "Failed writing temporary configuration for '%s'", ini.c_str());
      return 1;
    }
  // Do not alter DateLastModified: this changes configuration, not index data.
  if (rename(temp.c_str(), ini.c_str()) != 0)
    {
      message_log(LOG_ERRNO, "Cannot replace configuration '%s'", ini.c_str());
      remove(temp.c_str());
      return 1;
    }
  cout << "Applied " << source << " to " << ini
       << (defaults ? " (defaults)" : " (overrides)") << endl;
  STRLIST includes;
  merged.ProfileGetString("PEER", "IncludeFields", &includes);
  WarnUnmatchedPeerIncludes(includes, fieldNames);
  return 0;
}

extern "C" {
  int _Iutil_main(int argc, char **argv);
};

int _Iutil_main(int argc, char **argv)
{

#ifdef __GNUG__
  // cout is a performance disaster in libg++ unless we do this.
  ios::sync_with_stdio (0);
#endif
/*
  if (argc < 2) return -1;
  cerr << "Path=" << argv[1] << endl;
  cerr << "Dir=" << argv[2] << endl;
  cerr << "Relative Path = " << RelativizePathname(argv[1], argv[2]) << endl;
  return 0;
*/

  if (argc < 2) {
    cout << endl << "Quarry util, Version " << __IB_Version
    << " " << __DATE__ << " (" << __HostPlatform << ")" << endl ;
//    << __CopyrightData << endl << endl;
    cout << "Usage is: " << argv[0] << " [-d db] [options]" << endl
      << "Options:" << endl
      << " -d (X)         // Use (X) as the root name for database files." << endl
      << " -id (X)        // Select document with docid (X)." << endl
      << " -thes (X)      // File (X) contains Thesaurus." << endl
      << " -import (X)    // Import database: (X) as the root name for imported db files." << endl
      << " -centroid      // Create centroid." << endl
      << " -v             // View list of documents in the database." << endl
      << " -vl            // View list of documents with metadata (view long format)." << endl
      << " -vf            // View list of fields defined in the database (view fields)." << endl
      << " -vfe           // View list of fields and their file paths (view fields extended)." << endl
      << " -vi            // View summary information about the database/record (view info)." << endl
      << " -mdt           // Dump MDT (debug option)." << endl
      << " -inx           // Dump INX (debug option)." << endl
      << " -check         // Check INX for consistency (WARNING: Slow and I/O expensive!)." << endl
      << " -skip [offset] // Skip offset in above test" << endl
      << " -level NN      // Set message level to NN (0-255)." << endl
      << " -newpaths      // Prompt for new pathnames for files." << endl 
      << " -relative (Dir)// Relativize all paths with respect to (Dir)." << endl
      << "                // \".\" is current directory, \"\" is db path." << endl
      << " -mvdir old=new // Change all paths old to new." << endl
      << "                // Example: /opt=/var will change /opt/main.html to /var/main.html but" << endl
      << "                // not change /opt/html/main.html (see -dirmv below to change base of tree)" << endl
      << " -dirmv old=new // Move the base of tree from old to new." << endl
      << "                // Example: /opt=/var will change /opt/html/main.html to /var/html/main.html etc." << endl
      << " -del key       // Mark individual documents (by key) to be deleted from database." << endl
      << "                // Note: to remove records by file use the Idelete command instead." << endl
      << " -del_expired   // Mark expired documents as deleted." << endl
      << " -autodelete    // Set the autodelete expired flag to true." << endl
      << " -deferdelete   // Set the autodelete expired flag to false." << endl
      << " -undel key     // Unmark documents (by key) that were marked for deletion." << endl
      << " -c             // Cleanup database by removing unused data (useful after -del)." << endl
      << " -erase         // Erase the entire database." << endl
      << " -g (X)         // Use (X) as Stopwords list (language)." << endl
      << " -gl0]          // Clear external stopwords list and use default." << endl
      << " -gt (X)        // Set (X) as the global document type for the database." << endl
      << "                // Specify X as * to get a list of available doctypes." << endl
      << " -gt0           // Clear the global document type for the database." << endl
      << " -server host   // Set the server hostname or IP address." << endl
      << " -web URL=base  // map base/XXX -> URL/XXX (e.g. http://www.nonmonotonic.com/=/var/html-data/nonmonotonic.net/)." << endl
      << " -mirror ROOT   // Set Mirror root." << endl
      << " -collapse      // Collapse last two database indexes." << endl
      << " -optimize      // Optimize database indexes." << endl
      << " -pcache (X)    // Set presentation cache base directory to (X)." << endl
      << "                // Uses X/<DATABASE> for files. (X) must exist and be writable." << endl
      << " -fill (X)[,..] // Fill the headline cache (not CacheDir must be set beforehand!) for the" << endl
      << "                // different record syntaxes (,-list), where (X) is the Record Syntax OID" << endl
      << "                // or any of the \"shorthand names\" HTML, SUTRS, USMARC, XML." << endl
      << " -clip (NN)     // Set Db Search cut-off default." << endl
      << " -priority (N.N)// Set priority factor." << endl
      << " -title (X)     // Set database title to (X)." << endl
      << " -copyright (X) // Set database copyright statement." << endl
      << " -comments (X)  // Set database comments statement." << endl
      << " PEER/SIBLING structural-container field policies (not a general search-field filter):" << endl
      << " -list-templates // List bundled Cirrus and patent PEER/SIBLING recipes." << endl
      << " -inject (X)    // Apply named recipe or INI/XML file; overrides existing settings." << endl
      << " -inject-default (X) // Apply recipe as defaults; existing settings take priority." << endl
      << " -show-peer     // Show PEER-eligible container fields and unmatched include patterns." << endl
      << "                // Covers PEER/PEERb/PEERa and supported SIBLING-to-PEER rewrites." << endl
      << "                // Example Isearch RPN: A B AND C D AND AND SIBLING." << endl
      << "                // Bundled recipes do not change indexing or ordinary term matching." << endl
      << "                // Custom INI/XML recipes may set other options; see docs/PeerFieldPolicy.md." << endl
      << " -o (X)         // Document type specific option." << endl << endl
      << "Example:  "<< argv[0] << " -d POETRY -del key1 key2 key3" << endl 
      << "          "<< argv[0] << " -d LITERATURE -import POETRY" << endl
      << "          "<< argv[0] << " -d WIKI -inject cirrus-wikipedia" << endl
      << "          "<< argv[0] << " -d WIKI -show-peer" << endl << endl;
    return 0;
  } 
  STRLIST         DocTypeOptions;
  DOCTYPE_ID      GlobalDoctype;
  STRING          Title, Comments, Copyright;
  STRING          Server, URL, Pages, Mirror;
  STRING          RecordID;
  STRING          CacheDir;
  STRING          StoplistFilename;
  STRING          FillCacheSyntax;
  INT             SetGlobalDoctype = 0;
  INT             SetStoplist = 0;
  INT             Clip = 0;
  DOUBLE          PriorityFactor =  1.192092896E-07F;
  STRING          Flag;
  STRING          DBName;
  STRING          OldDir, NewDir;
  STRING          OldDirBase, NewDirBase;
  STRING          RootDir;
  STRLIST         WordList;
  INT             DebugFlag = 0;
  INT             Skip = 0;
  INT             EraseAll = 0;
  INT             PathChange = 0;
  INT             DeleteByKey = 0;
  INT		  DeleteExpired = 0;
  INT             AutoDelete = -1;
  INT             UndeleteByKey = 0;
  INT             Cleanup = 0;
  INT             View = 0;
  INT             ViewInfo = 0;
  bool            ViewLL = false;
  bool            ViewFields = false;
  INT             DumpMdt = 0;
  INT             DumpInx = 0;
  INT             CheckInx = 0;
  INT             Scan = 0;
  INT             mvDirs = 0;
  INT             relPaths = 0;
  INT             dirsMv = 0;
  bool            viewFieldsExtended = false;
  STRING          ScanField;
  STRING          InjectTemplate;
  bool            InjectDefaults = false;
  bool            ListTemplates = false;
  bool            ShowPeer = false;

  INT             Optimize = 0;
  INT             Collapse = 0;

  STRING          SynonymFileName;
  INT             Synonyms = 0;
  INT             DoCentroid = 0;

  STRING          ImportDb;

  // INT Recursive = 0;
  // INT AppendDb = 0;
  // UINT4 MemoryUsage = 0;
  INT             x = 0;
  INT             LastUsed = 0;
  char           *argv0 = argv[0];

  if (argv0 == NULL) argv0 = (char *)"Iutil";

   __Register_IB_Application(argv0,  stderr, false);
#define DEF_LOG (LOG_PANIC|LOG_FATAL|LOG_ERROR|LOG_ERRNO|LOG_WARN|LOG_NOTICE|LOG_INFO)
  log_init(DEF_LOG, argv[0], stderr);
  while (x < argc) {
    if (argv[x][0] == '-') {

      // process --opt as -opt
      Flag = argv[x][1] == '-' ? argv[x] + 1 : argv[x];

      if (Flag.Equals ("-api")) {
          cout << "API " << __IB_Version << "/" << (DoctypeDefVersion & 0xFFF)
           << "  built with: " << __CompilerUsed  << " (" <<  __HostPlatform << ")" << endl;
          LastUsed = x;
	  if (x + 1 == argc) return 0;
      } else if (Flag.Equals("-m")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No option specified after %s", Flag.c_str());
	  return 0;
	}
	LastUsed = x;
      } else if (Flag.Equals("-o")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No option specified after %s", Flag.c_str());
	  return 0;
	}
	STRING          S;
	S = argv[x];
	DocTypeOptions.AddEntry(S);
	LastUsed = x;
      } else if (Flag.Equals("-S")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No field specified after %s", Flag.c_str());
	  return 0;
	}
	ScanField = argv[x];
	Scan = 1;
	LastUsed = x;
      } else if (Flag.Equals("-inject") || Flag.Equals("-inject-default")) {
        InjectDefaults = Flag.Equals("-inject-default");
        if (++x >= argc)
          {
            message_log(LOG_ERROR, "Missing INI/XML template after %s", Flag.c_str());
            return 1;
          }
        InjectTemplate = argv[x];
        LastUsed = x;
      } else if (Flag.Equals("-list-templates")) {
        ListTemplates = true;
        LastUsed = x;
      } else if (Flag.Equals("-show-peer")) {
        ShowPeer = true;
        LastUsed = x;
      } else if (Flag.Equals("-d")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No database name specified after %s", Flag.c_str());
	  return 0;
	}
	DBName = argv[x];
	LastUsed = x;
      } else if (Flag.Equals("-id")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No key specified after %s", Flag.c_str());
          return 0;
        }
        RecordID = argv[x];
        LastUsed = x;
      } else if (Flag.Equals("-pcache")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No directory specified after %s", Flag.c_str());
          return 0;
        }
        CacheDir = argv[x];
        LastUsed = x;
      } else if (Flag.Equals("-fill")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No OID specified after %s", Flag.c_str());
          return 0;
        }
	FillCacheSyntax = argv[x];
	if (FillCacheSyntax ^= "html")
	  FillCacheSyntax = HtmlRecordSyntax;
	else if (FillCacheSyntax ^= "sutrs")
	  FillCacheSyntax = SutrsRecordSyntax;
	LastUsed = x;
      } else if (Flag.Equals("-title")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No title string specified after %s", Flag.c_str());
          return 0;
        }
        Title = argv[x];
        LastUsed = x;
     } else if (Flag.Equals("-copyright") || Flag.Equals("-R")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No copyright string specified after %s", Flag.c_str());
          return 0;
        }
        Copyright = argv[x];
        LastUsed = x;
     } else if (Flag.Equals("-comments")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No comments string specified after %s", Flag.c_str());
          return 0;
        }
        Comments = argv[x];
        LastUsed = x;
     } else if (Flag.Equals("-server")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No hostname specified after %s", Flag.c_str());
          return 0;
        }
        Server = argv[x];
        LastUsed = x;
     } else if (Flag.Equals("-clip")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No number specified after %s", Flag.c_str());
          return 0;
        }
        Clip = atoi(argv[x]);
        LastUsed = x;
     } else if (Flag.Equals("-priority")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No number specified after %s", Flag.c_str());
          return 0;
        }
        PriorityFactor = atof(argv[x]);
        LastUsed = x;
      } else if (Flag.Equals("-web")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No arg specified after %s", Flag.c_str());
          return 0;
        }
        URL = argv[x];
        Pages = argv[x];
        STRINGINDEX pos = URL.Search("=");
        if (pos == 0)
          {
            message_log (LOG_FATAL, "Option error: Usage for %s is URL=Base", Flag.c_str());
            return -1;
          }
        URL.EraseAfter(pos-1);
        AddTrailingSlash(&URL);
        Pages.EraseBefore(pos+1);
        AddTrailingSlash(&Pages);
        LastUsed = x;
	LastUsed = x;
     } else if (Flag.Equals("-mirror")) {
        if (++x >= argc) {
          message_log (LOG_FATAL, "Option error: No directory specified after %s", Flag.c_str());
          return 0;
        }
        Mirror = argv[x];
        LastUsed = x;
      } else if (Flag.Equals("-gt")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No document type specified after %s (use -gt0 for no type)", Flag.c_str());
	  return 0;
	}
	if (*(argv[x]) == '*') {
	  PrintDoctypeList();
	} else {
	  GlobalDoctype = argv[x];
	  SetGlobalDoctype = 1;
	}
	LastUsed = x;
      } else if (Flag.Equals("-gl")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No Stopwords id specified after %s (use -gl0 for default)", Flag.c_str());
	  return 0;
	}
	StoplistFilename = argv[x];
	SetStoplist = 1;
	LastUsed = x;
      } else if (Flag.Equals("-gt0")) {
	GlobalDoctype = "";
	SetGlobalDoctype = 1;
	LastUsed = x;
      } else if (Flag.Equals("-gl0")) {
	StoplistFilename = "";
	SetStoplist = 1;
	LastUsed = x;

      } else if (Flag.Equals("-centroid")) {
        DoCentroid = 1;
        LastUsed = x;
      } else if (Flag.Equals("-syn") || (Flag.Equals("-thes"))) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No synonym file name specified after %s", Flag.c_str());
          return -1;
        }
        SynonymFileName = argv[x];
        Synonyms = 1;
        LastUsed = x;
      } else if (Flag.Equals("-import")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No db name specified after %s", Flag.c_str());
	  return -1;
	}
	ImportDb = argv[x];
	LastUsed = x;
      } else if (Flag.Equals("-skip")) {
	if ((x+1 < argc) && isdigit (*argv[x+1]))
	  {
	    Skip = atoi(argv[x + 1]);
	    x++;
	  }
	LastUsed = x;
      } else if (Flag.Equals("-debug")) {
	DebugFlag = 1;
	if (x + 1 < argc) {
	  if (isdigit(*argv[x + 1])) {
	    Skip = atoi(argv[x + 1]);
	    x++;
	  }
	}
        __Register_IB_Application(argv0, stderr, DebugFlag);
	log_init (LOG_ALL);
	LastUsed = x;
      } else if (Flag.Equals("-erase")) {
	EraseAll = 1;
	LastUsed = x;
      } else if (Flag.Equals("-dirmv")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No directories specified after %s", Flag.c_str());
          return -1;
        }
        OldDirBase = argv[x];
        NewDirBase = argv[x];
        STRINGINDEX pos = OldDirBase.Search("=");
        if (pos == 0)
          {
	    message_log (LOG_FATAL, "Option error: Usage for %s is OldDir=NewDir", Flag.c_str()); 
            return -1;
          }
        OldDirBase.EraseAfter(pos-1);
	AddTrailingSlash(&OldDirBase);
        NewDirBase.EraseBefore(pos+1);
	AddTrailingSlash(&NewDirBase);
        dirsMv = 1;
        LastUsed = x;
     } else if (Flag.Equals("-mvdir")) {
	if (++x >= argc) {
	  message_log (LOG_FATAL, "Option error: No directories specified after %s", Flag.c_str()); 
          return -1;
        }
	OldDir = argv[x];
        NewDir = argv[x];
  	STRINGINDEX pos = OldDir.Search("=");
	if (pos == 0)
	  {
	    message_log (LOG_FATAL, "Option error: Usage for %s is OldDir=NewDir", Flag.c_str()); 
	    return -1;
	  }
	OldDir.EraseAfter(pos-1);
	AddTrailingSlash(&OldDir);
	NewDir.EraseBefore(pos+1);
	AddTrailingSlash(&NewDir);
	mvDirs = 1;
        LastUsed = x;
     } else if (Flag.Equals("-relative")) {
        if (++x >= argc)
	  RootDir = NulString;
	else
	  RootDir = argv[x];
	if (RootDir == ".")
	  RootDir = GetCwd();
	if (RootDir.GetLength() && isspace(RootDir.GetChr(1)))
	  RootDir = NulString;
        relPaths = 1;
        LastUsed = x;
      } else if (Flag.Equals("-newpaths")) {
	PathChange = 1;
	LastUsed = x;
      } else if (Flag.Equals("-v")) {
	View = 1;
	LastUsed = x;

     } else if (Flag.Equals("-vl") ||   Flag.Equals("-ll")) {
        ViewLL = true;
        LastUsed = x;
      } else if (Flag.Equals("-mdt")) {
        DumpMdt = 1;
        LastUsed = x;
      } else if (Flag.Equals("-inx")) {
	DumpInx = 1;
	CheckInx = 0;
	LastUsed = x;
      } else if (Flag.Equals("-check")) {
	CheckInx = 1;
	DumpInx = 1;
	LastUsed = x;
      } else if (Flag.Equals("-vf")) {
	ViewFields = true;
	LastUsed = x;
      } else if (Flag.Equals("-vfe")) {
	viewFieldsExtended = true;
	LastUsed = x;
      } else if (Flag.Equals("-vi")) {
	ViewInfo = 1;
	LastUsed = x;
      } else if (Flag.Equals("-del")) {
	DeleteByKey = 1;
	LastUsed = x;
      } else if (Flag.Equals("-del_expired")) {
	DeleteExpired = 1;
	LastUsed = x;
      } else if (Flag.Equals("-autodelete")) {
	AutoDelete = 1;
	LastUsed = x;
     } else if (Flag.Equals("-deferdelete")) {
        AutoDelete = 0;
        LastUsed = x;
      } else if (Flag.Equals("-undel")) {
	UndeleteByKey = 1;
	LastUsed = x;
      } else if (Flag.Equals("-c")) {
	Cleanup = 1;
	LastUsed = x;
      } else if (Flag.Equals("-optimize") || Flag.Equals("-optimise")) {
	Optimize = 1;
	LastUsed = x;
      } else if (Flag.Equals("-collapse")) {
	Collapse = 1;
	LastUsed = x;
      } else if (Flag.Equals ("-level")) {
        if (++x >= argc) {
	  message_log (LOG_FATAL, "Usage: No level specified after -level.");
	  return 2;
	}
	log_init((int)(strtol (argv[x], NULL, 10) & 0xFF));
	LastUsed = x;
     }

    }
    x++;
  }


#if 0
 IO remote("http://www.bsn.com/");
 char buff[1026];
 int result = remote.read(buff, 1024, 1);
 cerr << ">" << result << endl;
 IO remote2("http://www.bsn.com/");
#endif


  message_log (LOG_INFO, "Iutil %s (%s)", __IB_Version, __HostPlatform);
  if (ListTemplates)
    {
      const STRING cirrus = FindManagedProfile("cirrus-wikipedia");
      const STRING patents = FindManagedProfile("patents");
      cout << "cirrus-wikipedia  - Cirrus Wikipedia NDJSON: "
           << (cirrus.IsEmpty() ? "(not installed)" : cirrus.c_str()) << endl;
      cout << "patents           - US patent Green Book: "
           << (patents.IsEmpty() ? "(not installed)" : patents.c_str()) << endl;
      cout << "Bundled recipes configure PEER/SIBLING structural-container fields," << endl
           << "not ordinary term search fields; no reindexing is required." << endl;
      cout << "An explicit INI/XML file path is also accepted (and may set other options)." << endl;
      return 0;
    }
  if (!InjectTemplate.IsEmpty() && DBName.IsEmpty())
    {
      message_log(LOG_ERROR, "Specify -d <physical-index> when injecting a template");
      return 1;
    }
  if (!InjectTemplate.IsEmpty() && ShowPeer)
    {
      message_log(LOG_ERROR, "Apply a template and inspect PEER in separate Iutil invocations");
      return 1;
    }
  if (DBName.IsEmpty()) {
    DBName = __IB_DefaultDbName;
    message_log (LOG_WARN, "No database name specified! Using default \"%s\"", DBName.c_str() );
  }
  x = LastUsed + 1;

  // RECLIST reclist;
  // RECORD record;
  // STRING PathName, FileName;

  STRING          S;
  INT             NumWords = argc - x;
  INT             z = x;
  for (z = 0; z < NumWords; z++) {
    S = argv[z + x];
    WordList.AddEntry(S);
  }

  // we need to prevent bad combinations of options, such as -erase and -del together

  VIDB           *vdb;
  IDB            *pdb;

  if ((vdb = new VIDB(DBName, DocTypeOptions)) == NULL)
    {
      message_log (LOG_PANIC, "Could not create VIDB!");
      return -1;
    }
  if (vdb->GetTotalDatabases() > 1)
    {
      int n = vdb->GetTotalDatabases();
      message_log (LOG_ERROR, "Usage ERROR: Virtual Collection contains %d indexes.", n);
      delete vdb;
      if (n > 1) message_log (LOG_PANIC, "Sorry, this program is designed ONLY FOR SINGLE REAL INDEXES!");
      return -1;
    }

  pdb = (IDB *)vdb->GetIDB (1); // Get the IDB
  if (pdb == NULL)
    {
      delete vdb;
      return -1;
    }

  if (!InjectTemplate.IsEmpty())
    {
      if (!pdb->IsDbCompatible())
        {
          message_log(LOG_ERROR, "Database must be compatible before applying a template");
          delete vdb;
          return 1;
        }
      const STRING ini = pdb->ComposeDbFn(DbExtDbInfo);
      // Snapshot the physical DFDT before closing the database. Validation is
      // informational: even deliberately narrow recipes remain applicable.
      std::vector<STRING> fieldNames;
      if (const DFDT *dfdt = pdb->GetDfdt())
        {
          fieldNames.reserve(dfdt->GetTotalEntries());
          for (size_t i = 1; i <= dfdt->GetTotalEntries(); ++i)
            {
              DFD dfd;
              if (dfdt->GetEntry(i, &dfd))
                fieldNames.push_back(dfd.GetFieldName());
            }
        }
      // Close the existing IDB before directly replacing its configuration;
      // otherwise its in-memory registry could overwrite the new policy.
      delete vdb;
      return ApplyManagedProfile(ini, InjectTemplate, InjectDefaults, fieldNames);
    }

  if (ImportDb.GetLength())
    {
       IDB *import_pdb = new IDB (ImportDb, DocTypeOptions);
       if (import_pdb != NULL)
	{
	  cout << "Importing " << ImportDb << " ..." << endl;
	  pdb->ImportIndex(import_pdb);
	  cout << "[Done]" << endl;
	  delete import_pdb;
	}
       else
	message_log (LOG_ERROR, "Could not open '%s' for import!", ImportDb.c_str());
    }

  if (DebugFlag) {
//  pdb->SetDebugSkip(Skip);
    pdb->DebugModeOn();
  }

  if (!CacheDir.IsEmpty())
    pdb->SetCacheDir(CacheDir);
  if (!FillCacheSyntax.IsEmpty())
    {
      STRLIST list (FillCacheSyntax, ',');
      message_log (LOG_INFO, "Filling HeadlineCache for: %s", FillCacheSyntax.c_str());
      for (const STRLIST *p = list.Next(); p != &list; p = p->Next())
	{
	  STRING Syntax = p->Value();
	  if (Syntax.IsEmpty())
	    continue;
	  if (Syntax ^= "html")
	    Syntax = HtmlRecordSyntax;
	  else if (Syntax ^= "sutrs")
	    Syntax = SutrsRecordSyntax;
	  else if (Syntax ^= "usmarc")
	    Syntax = UsmarcRecordSyntax;
	  else if (Syntax ^= "xml")
	    Syntax = XmlRecordSyntax;
	  else if (Syntax ^= "sgml")
	    Syntax = SgmlRecordSyntax;
	  pdb->FillHeadlineCache(Syntax);
	}
    }
  if (Clip >= 0)
    pdb->SetDefaultDbSearchCutoff(Clip);
  if (PriorityFactor != 1.192092896E-07F)
    pdb->SetDefaultPriorityFactor(PriorityFactor);
  if (!Title.IsEmpty())
    pdb->SetTitle(Title);
  if (!Comments.IsEmpty())
    pdb->SetComments(Comments);
  if (!Copyright.IsEmpty())
    pdb->SetCopyright(Copyright);
  if (!Server.IsEmpty())
    pdb->SetServerName(Server);
  if (!Mirror.IsEmpty())
    pdb->SetMirrorBaseDirectory(Mirror);
  if (!URL.IsEmpty())
    pdb->SetHTTPServer(URL);
  if (!Pages.IsEmpty())
    pdb->SetHTTPPages(Pages);

  if (!pdb->IsDbCompatible()) {
    cout << "The specified database is not compatible with this version of Iutil." << endl;
    cout << "Please use matching versions of Iindex, Isearch, and Iutil." << endl;
    delete          vdb;
    return 0;
  }

  if (ShowPeer)
    {
      const std::vector<unsigned char>& eligible = pdb->GetPeerFieldEligibility();
      std::vector<STRING> fieldNames;
      fieldNames.reserve(eligible.size());
      size_t selected = 0;
      for (size_t i = 1; i <= eligible.size(); ++i)
        {
          DFD dfd;
          if (!pdb->DfdtGetEntry(i, &dfd)) continue;
          fieldNames.push_back(dfd.GetFieldName());
          const bool yes = eligible[i - 1] != 0;
          if (yes) ++selected;
          cout << (yes ? "+ " : "- ") << dfd.GetFieldName() << endl;
        }
      cout << "PEER eligible fields: " << selected << "/" << eligible.size() << endl;
      // IDB::ProfileGetString joins registry entries with the MagicSep byte.
      STRLIST includes;
      includes.Split('\001', pdb->ProfileGetString("PEER", "IncludeFields"));
      WarnUnmatchedPeerIncludes(includes, fieldNames);
      if (!eligible.empty() && selected == 0)
        cerr << "Warning: no PEER fields are eligible; check template patterns with -vf." << endl;
      delete vdb;
      return 0;
    }
  if (Optimize) {
    pdb->MergeIndexFiles();
  }
  if (Collapse) {
    pdb->CollapseIndexFiles();
  }
  if (DoCentroid)
    pdb->CreateCentroid();
  if (Scan) {
    STRLIST         Words;
    STRING          s;
    pdb->Scan(&Words, ScanField);
    size_t          Total = Words.GetTotalEntries();
    for (size_t i = 1; i <= Total; i++)
      printf("%s\n", Words.GetEntry(i).c_str());
  }

  if (DeleteExpired) {
      size_t    expired = pdb->DeleteExpired();
      if (expired)
	cout << expired << " records were expired and marked as deleted." << endl;
  }
  if (AutoDelete != -1) pdb-> setAutoDeleteExpired( AutoDelete ? true : false);

  if (ViewInfo) {
    if (RecordID.IsEmpty()) {
      STRING          S;
      INT             x, y, z;
      pdb->GetDbFileStem(&S);
      cout << "Database name: " << S << endl;
      DOCTYPE_ID GlobalDoc = pdb->GetGlobalDoctype();
      if (!GlobalDoc) {
        S = "(none)";
      } else S = GlobalDoc.DocumentType();
      cout << "Global document type: " << S << endl;

      cout << "Total Number of Words: " 
	<< pdb->GetTotalWords() << " (" << pdb->GetTotalUniqueWords() << " unique to " 
	<< pdb->GetDbSisLimit() << " characters)" << endl;
      y = pdb->GetTotalRecords();
      cout << "Total number of documents: " << y << endl;
      z = 0;
      for (x = 1; x <= y; x++) {
        if (pdb->GetDocumentDeleted(x)) {
  	z++;
        }
      }
      cout << "Documents marked as deleted: " << z << endl;

    } else {
      // Show the Info for the Record
      RECORD Record;
      RESULT Result;

      if (pdb->KeyLookup(RecordID, &Result))
        {
	  pdb->GetDocumentInfo(Result.GetMdtIndex(), &Record);
	  SRCH_DATE date;
	  cout << 
	      "  Headline: " <<  pdb->Headline(Result) << endl <<
	      "  Key: " << Record.GetKey() << endl << 
              "  Path: " << Record.GetFullFileName() <<
	      "  [" << Record.GetRecordStart() << "-" << Record.GetRecordEnd() << "]" << endl <<
	      "  Type: " << Record.GetDocumentType() /*.DocumentType()*/ <<endl <<
	      "  Locale: " << Record.GetLocale().LocaleName() << endl;
	   if ((date = Record.GetDate()).Ok())
	      cout << " Date: " << date.RFCdate() << endl;
          if ((date = Record.GetDateCreated()).Ok())
              cout << " Created: " << date.RFCdate() << endl;
          if ((date = Record.GetDateModified()).Ok())
              cout << " Modified: " << date.RFCdate() << endl;
          if ((date = Record.GetDateExpires()).Ok())
              cout << " Expires: " << date.RFCdate() << endl;

	}
      else
	message_log (LOG_ERROR, "No such record defined by '%s'", RecordID.c_str());
    }
  }
  if (SetGlobalDoctype) {
    pdb->SetGlobalDoctype(GlobalDoctype);
    if (GlobalDoctype.DocumentType().IsEmpty()) {
      message_log(LOG_INFO, "Global document type cleared.");
    } else {
      message_log(LOG_INFO, "Global document type set to %s.", GlobalDoctype.c_str());
    }
  }
  if (SetStoplist) {
    pdb->SetGlobalStoplist(StoplistFilename);
    if (StoplistFilename == "") {
      message_log(LOG_INFO, "Global Stopwords list cleared.");
    } else {
      message_log(LOG_INFO, "Global Stopwords list set to %s.", (const char *) StoplistFilename);
    }
  }
  if (Synonyms) {
    THESAURUS MyThesaurus;
    if (MyThesaurus.Compile(SynonymFileName, DBName, true))
      message_log (LOG_INFO, "Thesaurus '%s' compiled.", SynonymFileName.c_str());
    else
      message_log (LOG_ERROR, "Compile of thesaurus '%s' failed.", SynonymFileName.c_str());
  }
  if (EraseAll) {
    cout << "Erasing database files ..." << endl;
    pdb->KillAll();
    delete          vdb;
    cout << "Database files erased." << endl;
    return 0;
  }
  if (dirsMv) {
    INT             y = pdb->GetTotalRecords();
    RECORD          Record;
    STRING          OldPath;
    int             count = 0;
    size_t          len = OldDirBase.GetLength();

    message_log (LOG_INFO, "Moving %s -> %s", OldDirBase.c_str(), NewDirBase.c_str());
    for (INT x = 1; x <= y; x++) {
        pdb->GetDocumentInfo(x, &Record);
        OldPath = Record.GetPath();
        if (strncmp(OldPath.c_str(), OldDirBase, len) == 0)
          {
	    OldPath.EraseBefore(len+1);
            Record.SetPath(  NewDirBase+OldPath );
            pdb->SetDocumentInfo(x, Record);
            count++;
          }
    }
   message_log (LOG_INFO, "Done. Changed %d paths (%u).", count, y);
  }
  if (mvDirs) {
    INT             y = pdb->GetTotalRecords();
    RECORD          Record;
    STRING          OldPath;
    int             count = 0;


    message_log (LOG_INFO, "Moving %s -> %s", OldDir.c_str(), NewDir.c_str());
    for (INT x = 1; x <= y; x++) {
        pdb->GetDocumentInfo(x, &Record);
        Record.GetPath(&OldPath);
	if (OldPath == OldDir)
	  {
	    Record.SetPath(NewDir);
	    pdb->SetDocumentInfo(x, Record);
	    count++;
	  }
    }
   message_log (LOG_INFO, "Done. Changed %d paths (%u).", count, y);
  }
  if (PathChange) {
    message_log(LOG_INFO, "Scanning database for file paths ...");
    INT             y = pdb->GetTotalRecords();
    if (y) {
      cerr << "Enter new path or <Return> to leave unchanged:" << endl;
      RECORD          Record;
      PCHR            p;
      STRING          OldPath, NewPath;
      STRLIST         PathList;
      CHR             s[512];
      for (INT x = 1; x <= y; x++) {
	pdb->GetDocumentInfo(x, &Record);
	Record.GetPath(&OldPath);
	p = OldPath.NewCString();
	PathList.GetValue(p, &NewPath);
	delete[] p;
	if (NewPath == "") {
	  cerr << "Path=[" << OldPath << "]" << endl;
	  cerr << "    > ";
	  // cin.getline(s, 512, '\n');
	  char *tp = fgets(s, sizeof(s), stdin);
	  if (tp == NULL)
	    s[0] = '\0';

	  if (s[0] == '\0') {
	    NewPath = OldPath;
	  } else {
	    NewPath = s;
	  }
	  Record.SetPath(NewPath.Trim(true));
	  OldPath += "=";
	  OldPath += NewPath;
	  PathList.AddEntry(OldPath);
	} else {
	  Record.SetPath(NewPath);
	}
	pdb->SetDocumentInfo(x, Record);
      }
      cerr  << "Done." << endl;
    }
  }
  if (relPaths) {
    INT             y = pdb->GetTotalRecords();
    RECORD          Record;
    PATHNAME        Pathname;
    STRING          path;

    if (!RootDir.IsEmpty())
      pdb->SetWorkingDirectory(RootDir);
    else
      RootDir = pdb->GetWorkingDirectory();

    if (!IsRootDirectory(RootDir)) {
      pdb->setUseRelativePaths(true);
      message_log (LOG_INFO, "Relativizing around '%s' (%d records)", RootDir.c_str(), y);
      for (INT x = 1; x <= y; x++) {
        pdb->GetDocumentInfo(x, &Record);
        pdb->SetDocumentInfo(x, Record);
      }
      message_log (LOG_INFO, "Done.");
    }
  }

  if (DeleteByKey) {
    message_log(LOG_INFO, "Marking documents as deleted ...");
    INT             x, z;
    INT             y = 0;
    STRING          S;
    z = WordList.GetTotalEntries();
    for (x = 1; x <= z; x++) {
      WordList.GetEntry(x, &S);
      y += pdb->DeleteByKey(S);
    }
    message_log(LOG_INFO, "%d document(s) marked as deleted.", y);
  }
  if (UndeleteByKey) {
    message_log(LOG_INFO, "Removing deletion mark from documents ...");
    INT             x, z;
    INT             y = 0;
    STRING          S;
    z = WordList.GetTotalEntries();
    for (x = 1; x <= z; x++) {
      WordList.GetEntry(x, &S);
      y += pdb->UndeleteByKey(S);
    }
    message_log(LOG_INFO, "Deletion mark removed for %d document(s).", y);
  }
  if (Cleanup) {
    message_log(LOG_INFO, "Cleaning up database (removing deleted documents) ...");
    INT             x = pdb->CleanupDb();
    message_log(LOG_INFO, "%d document(s) were removed.", x);
  }

  if (ViewFields || viewFieldsExtended) {
    DFDT            Dfdt;
    DFD             Dfd;
    FIELDTYPE       fieldtype;
    STRING          S;

    pdb->GetDfdt(&Dfdt);
    INT             y = Dfdt.GetTotalEntries();
    STRING          message;

    if (y >= 1) {
      message << "The following " << y << " field(s) are defined in this database:";
      if (viewFieldsExtended) message << "\n";
    } else
      message = "No fields in this database";

    for (INT x = 1; x <= y; x++) {
      Dfdt.GetEntry(x, &Dfd);
      Dfd.GetFieldName(&S);
      message << " '" << S << "'";
      fieldtype = Dfd.GetFieldType();

      if (viewFieldsExtended) {
	const STRING path ( pdb->ComposeDbFn(Dfd.GetFileNumber()));
	message << "  -> " << path << "\n";

	if (!fieldtype.IsText())
          message << " '" << S << "'::" << fieldtype.c_str() << "  -> " << path << fieldtype.datatype() << "\n";
      } else if (!fieldtype.IsText())
        message << "::" << fieldtype.c_str();
    }
    cout << message << endl;
  }
  if (View || ViewLL) {
    RECORD          Record;
    const size_t    y = pdb->GetTotalRecords();
    DOCTYPE_ID      id;
    if (y < 1)
      cout << y << " Total Records (!!!)" << endl;
    for (size_t x = 1; x <= y; x++) {
      if (x == 1)
	cout << "     \tLocale\tDocType\t[Key] (Start - End) TTL File (* indicates deleted record)" << endl;
      pdb->GetDocumentInfo(x, &Record);
      if (!Record.IsBadRecord())
	{
	  int ttl;
	  cout << "[" << x << "]\t" 
		<< Record.GetLocale().LocaleName() << "\t"
		<< ((id = Record.GetDocumentType()).IsDefined() ? id : "(none)" ) 
		<< "\t[" << Record.GetKey() << "] ("
		<< Record.GetRecordStart() << " - " << Record.GetRecordEnd() << ") ";
	  if ((ttl = Record.TTL()) >= 0)
	    cout << ttl << " ";
	  else 
	    cout << "INF ";
	  cout << Record.GetFullFileName();
	  if (pdb->GetDocumentDeleted(x)) cout << " *";
	  cout << endl;

	  if (ViewLL) {
	    SRCH_DATE date;
	    RESULT Result;

	    if (pdb->KeyLookup(Record.GetKey(), &Result))
	      cout << "   Headline: " << pdb->Headline(Result) << endl;
            if ((date = Record.GetDate()).Ok())
              cout << "   Date: " << date.RFCdate() << endl;
            if ((date = Record.GetDateCreated()).Ok())
              cout << "   Created: " << date.RFCdate() << endl;
            if ((date = Record.GetDateModified()).Ok())
              cout << "   Modified: " << date.RFCdate() << endl;
            if ((date = Record.GetDateExpires()).Ok())
              cout << "   Expires: " << date.RFCdate() << endl;
	  }
	}
    }
  }
  if (DumpMdt)
    {
      MDT *MainMdtPtr = pdb->GetMainMdt();
      if (MainMdtPtr)
	MainMdtPtr->Dump(0, cout);
    }
  if (DumpInx)
    {
      INDEX *MainIndexPtr = pdb->GetMainIndex();
      if (MainIndexPtr)
	{
	  if (CheckInx)
	    {
	      size_t errors;
	      cout << "Checking Index (this can take some time)...";
	      flush(cout);
	      if ((errors = MainIndexPtr->CheckIndex(Skip)) > 0)
		cout << " " << errors << " error(s) encountered in index!" << endl;
	      else
		cout << "[OK]" << endl;
	    }
	  else
	    MainIndexPtr->Dump (Skip);
	}
    }
  message_log (LOG_INFO, "Done.");
  delete          vdb; // TO FIX A TEMP BUG...!!!!!!
  return 0;
}
