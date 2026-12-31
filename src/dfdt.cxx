/* Copyright (c) 2020-21 Project re-Isearch and its contributors: See CONTRIBUTORS.
It is made available and licensed under the Apache 2.0 license: see LICENSE */
#pragma ident  "@(#)dfdt.cxx"
/*-@@@
File:		dfdt.cxx
Description:	Class DFDT - Data Field Definitions Table
@@@*/


#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#ifndef VECTOR_INDEX
#include <filesystem>
#endif

#include "common.hxx"
#include "idbobj.hxx"
#include "dfdt.hxx"
#include "magic.hxx"

//#defined MAX_FIELD_PATHS 3000 /* Large TEI aggregations */

#define CHUNK 50
#define GROWTH(_X) (((3*(_X)/CHUNK) + 1)*CHUNK)

#ifndef FIELD_WILD_MATCH
#define FIELD_WILD_MATCH(_x, _y)  (_x).FieldMatch(_y)
#endif

static const char *FcCacheExtension = "c";


DFDT::DFDT ()
{
  MaxEntries = 0;
  Table = NULL;
  TotalEntries = 0;
  Sorted = true;
  Changed = false;
}

DFDT::DFDT (size_t InitialSize)
{
  MaxEntries = InitialSize;
  Table = MaxEntries ? new DFD[MaxEntries] : NULL;
  TotalEntries = 0;
  Sorted = true;
  Changed = false;
}


// Create from a file..
DFDT::DFDT (const STRING& FileName)
{
  MaxEntries = 0;
  Table = NULL;
  Sorted = true;
  Changed = false;

  LoadTable (FileName);
}

// Create from a file..
DFDT::DFDT (PFILE Fp)
{
  MaxEntries = 0;
  Table = NULL;
  Sorted = true;
  Changed = false;

  Read (Fp);
}


DFDT::DFDT (const DFDT& OtherDfdt)
{
  MaxEntries = 0;
  Table = NULL;
  *this = OtherDfdt;
}

bool DFDT::IsSystemFile (const STRING&) const
{
  return false;
}


DFDT& DFDT::operator =(const DFDT& OtherDfdt)
{
  const size_t OtherTotal = OtherDfdt.GetTotalEntries ();
  TotalEntries = 0;
  if (OtherTotal > MaxEntries)
    Resize (OtherTotal);

  Changed = false;
  for (TotalEntries = 0; TotalEntries < OtherTotal; TotalEntries++)
    Table[TotalEntries] = OtherDfdt.Table[TotalEntries];
  Sorted = OtherDfdt.Sorted; // Take the sort
  return *this;
}


DFDT& DFDT::Cat (const DFDT& OtherDfdt)
{
  const size_t OtherTotal = OtherDfdt.GetTotalEntries ();
  const size_t NewTotal = TotalEntries + OtherTotal;

  if (NewTotal >= MaxEntries)
    Resize(GROWTH(NewTotal));
  for (size_t i=0; i < OtherTotal; i++)
    Table[TotalEntries++] = OtherDfdt.Table[i];
  Sorted = false;
  return *this;
}

DFDT& DFDT::operator +=(const DFDT& OtherDfdt)
{
  return Cat(OtherDfdt); 
}

void DFDT::LoadTable (const STRING& FileName)
{
  TotalEntries = 0;
  PFILE fp = FileName.Fopen ("rb");
  if (fp)
    {
      const bool Ok = Read (fp);
      fclose (fp);
      if (Ok)
	LoadFcRanges(FileName + FcCacheExtension);
    }

}

bool DFDT::Read (PFILE fp)
{
  TotalEntries = 0;
  obj_t obj = getObjID(fp);
  if (obj != objDFDT)
    {
      PushBackObjID (obj, fp);
      return false;
    }

  UINT2 DfdCount;
  ::Read(&DfdCount, fp);

  if (DfdCount > MaxEntries)
    {
      if (Resize (DfdCount) == false) // Expand
	return false;
    }
  DFD dfd;
  ATTRLIST AttrList;
  for (size_t x = 0; x < DfdCount; x++)
    {
      INT2 FileNumber;
      ::Read(&FileNumber, fp);
      dfd.SetFileNumber(FileNumber);
      AttrList.Read(fp);
      dfd.SetAttributes (AttrList);
      Table[TotalEntries++] = dfd; // Instead of AddEntry
    }
  BYTE x;
  ::Read(&x, fp);
  Sorted = ((x == 1) ? true : false);
  if (!Sorted) Sort(); // Sort
  Changed = false;
  return true;
}

void DFDT::Flush(const STRING& FileName)
{
  if (Changed)
    SaveTable (FileName);
  else if (FcRangesChanged)
    SaveFcRanges(FileName + FcCacheExtension);
}

void DFDT::SaveTable (const STRING& FileName)
{
  if (TotalEntries)
    {
      PFILE fp = FileName.Fopen ("wb");
      if (fp)
	{
	  if (!Sorted) Sort();
	  Write (fp);
	  fclose (fp);
	  Changed = false;
	}

      SaveFcRanges(FileName + FcCacheExtension);
    }
  else if (-1 != FileName.Unlink ())
    {
      Changed = false;
    }
}


void DFDT::Write (PFILE fp) const
{
  putObjID(objDFDT, fp);
  ::Write((UINT2)TotalEntries, fp);
  for (size_t x = 0; x < TotalEntries; x++)
    {
      const UINT2 fn = Table[x].GetFileNumber ();
      ::Write(fn, fp);
      Table[x].GetAttributesPtr()->Write(fp);
    }
  ::Write(Sorted, fp); 
}

INT DFDT::GetNewFileNumber () const
{
#if 1
  return TotalEntries+1;
#else
  // We start at 001 so look untill we wrap around..
  size_t x;
  for (x = TotalEntries+1; x > 0; x = ((x+1)%(MAX_FIELD_PATHS)))
    {
      // Make sure its not already being used..
      bool Found = false;
      for (size_t y = 0; y < TotalEntries; y++)
	{
	  if (Table[y].GetFileNumber () == (INT)x)
	    {
	      Found = true;
	      break;
	    }
	}
      if (!Found) break;
    }
  return (INT)x;
#endif
}

void DFDT::FastAddEntry(const DFD& DfdRecord)
{
  STRING Fieldname ( DfdRecord.GetFieldName ());

  if (checkFieldName(Fieldname) == false)
    {
      return;
    }

  if (Sorted && TotalEntries > 1)
    {
      int res = Fieldname.FieldCmp( Table[TotalEntries].GetFieldName() );
      if (res == 0)
	return;
      else if (res < 0)
        Sorted = false;
    }
  // Need more room?
  if (TotalEntries == MaxEntries)
    Expand ();
  Table[TotalEntries++] = DfdRecord;
}

void DFDT::AddEntry(const DFD& DfdRecord)
{
  STRING Fieldname ( DfdRecord.GetFieldName ());

  if (checkFieldName(Fieldname) == false)
    {
      return;
    }


  // Need more room?
  if (TotalEntries == MaxEntries) Expand ();
  // Need to sort?
  if (!Sorted) Sort();

  // Insert into "the right place"
  size_t left = TotalEntries;
  if (left == 0) {
    const int newNum = GetNewFileNumber ();
    (Table[TotalEntries++] = DfdRecord).SetFileNumber (newNum);
    Changed = true;
    return;
  } else if (left == 1) {
    const int res = Fieldname.FieldCmp( Table[0].GetFieldName() );
    if (res != 0) {
      // Not already in list...
      const int newNum = GetNewFileNumber ();
      if (res < 0) {
	Table[TotalEntries++] = Table[0];
	(Table[0] = DfdRecord).SetFileNumber (newNum);
      } else {
	(Table[TotalEntries++] = DfdRecord).SetFileNumber (newNum);
      }
      Changed = true;
    } else {
       if (Table[0].GetFieldType() != DfdRecord.GetFieldType())
         {
           Table[0].SetFieldType(DfdRecord.GetFieldType());
           Changed = true;
         }
    }
    return;
  } else {
    for (size_t i = (left - 1) / 2, oip, low = 0, high = left - 1;;) {
      int             res;
      /* binary search */
      oip = i;
      if ((res = Fieldname.FieldCmp( Table[i].GetFieldName()  )) == 0) {
	if (Table[i].GetFieldType() != DfdRecord.GetFieldType())
	  {
	    Table[i].SetFieldType(DfdRecord.GetFieldType());
	    Changed = true;
	  }
	return; // Already available
      } else if (res < 0)
	high = i;
      else
	low = i;
      if (high - low <= 0 || (i = (high + low) / 2) == oip) {
	left = high;
	if ((res = Fieldname.FieldCmp( Table[left].GetFieldName())) > 0)
	  left++;
	else if (res == 0)
	  {
	    if (Table[left].GetFieldType() != DfdRecord.GetFieldType())
	      {
	        Table[left].SetFieldType(DfdRecord.GetFieldType());
	        Changed = true;
	      }
	    return; // Already in list
	  }
	break;
      }
    }
  }
  if (TotalEntries > left)
    {
      for (size_t i = TotalEntries; i > left; i--)
	Table[i] = Table[i-1];
      (Table[left] = DfdRecord).SetFileNumber (GetNewFileNumber ());
    }
  else
    (Table[TotalEntries] = DfdRecord).SetFileNumber (GetNewFileNumber ());
  TotalEntries++;

#if 0
  { cerr << "Dump after Add..:" << endl;
    for (size_t i=0; i < TotalEntries; i++) cerr << "\"" << Table[i].GetFieldName() << "\" ";
    cerr << endl; }
#endif

  Changed = true;
}

STRING DFDT::GetFieldName(size_t Index) const
{
  if (Index > TotalEntries || Index <= 0) return NulString;
  return Table[Index-1].GetFieldName();
}

// edz: speed-up search
size_t DFDT::Lookup (const STRING& FieldName) const
{
  static int lastIndex = 0;

  if (FieldName.IsEmpty()) return 0;
  
  STRING Field (FieldName);
  Field.ToUpper ();

  message_log(LOG_DEBUG, "DFDT Lookup (%s) // Total=%d", Field.c_str(), TotalEntries);

  // Lets look at the last...
  // The cached position is shared across tables, which may have fewer entries.
  if (lastIndex > 0 && (size_t)lastIndex <= TotalEntries &&
      (Table[lastIndex-1].GetFieldName () == Field)) {
    return lastIndex;
   }
#if 1
  if (!Field.IsPlain())
    {
      STRING nFieldName;
      if (FieldExists(Field, &nFieldName) == 1) {
	if (Field != nFieldName)
	  return Lookup(nFieldName);
      }
      return 0;
    }
#endif

  // Sanity check
  if ( checkFieldName(Field) == false) return 0;


  // Only bother when 3 or more..
  if (Sorted && TotalEntries > 3)
    {
      // Binary Search
      int high = TotalEntries, low = 0, ip = (high+low)/2;
      int oip;
      do {
	oip = ip;
	const INT x = Field.FieldCmp( Table[ip].GetFieldName () );
	if (x < 0 )
	  high = ip-1;
	else if (x > 0)
	  low = ip+1;
	else
	  return lastIndex = (ip + 1); // Found it
	if ((size_t)((ip = (high+low) / 2)) >= TotalEntries)
	  ip = TotalEntries - 1;
	else if (ip < 0)
	  ip = 0;
      } while (oip != ip);
    }
  else
    {
      // Linear search
      for (size_t i = 1; i <= TotalEntries; i++)
	{
	  size_t j = (lastIndex + i) % TotalEntries;
	  if (Table[j].GetFieldName () == Field)
	    return lastIndex = (j + 1); // Found it
	}
    }
  // Not found
#if 0
  { cerr << "\"" << Field << "\" not found. Dump: ";
    for (size_t i=0; i < TotalEntries; i++) cerr << "\"" << Table[i].GetFieldName() << "\" ";
    cerr << endl; }
#endif
  return 0;
}


INT DFDT::GetFileNumber (const STRING& FieldName) const
{
  size_t x = Lookup(FieldName);
  return x ? Table[x-1].GetFileNumber () : 0;
}

bool DFDT::IsNumericalField (const STRING& FieldName) const
{
  size_t x = Lookup (FieldName);
  if (x == 0)
    return false;
  return Table[x-1].GetAttributesPtr()->AttrGetFieldNumerical ();
}

FIELD_TYPE_STATE DFDT::GetFieldTypeState(const STRING& FieldName) const
{
  const size_t x = Lookup(FieldName);
  return x ? Table[x-1].GetAttributesPtr()->AttrGetFieldTypeState() :
             TypeStateUnknown;
}

bool DFDT::FreezeFieldType(const STRING& FieldName)
{
  const size_t x = Lookup(FieldName);
  if (!x) return false;

  const FIELD_TYPE_STATE previous = Table[x-1].GetAttributesPtr()->AttrGetFieldTypeState();
  if (previous != TypeStateFrozen)
    {
      Table[x-1].FreezeFieldType();
      if (Table[x-1].GetAttributesPtr()->AttrGetFieldTypeState() != previous)
        Changed = true;
    }
  return true;
}

bool DFDT::GetAttributes (const size_t Index, PATTRLIST AttributesBuffer) const
{
  if ((Index > 0) && (Index <= TotalEntries))
    {
      *AttributesBuffer = *(Table[Index-1].GetAttributesPtr ());
      return true;
    }
  return false;
}

bool DFDT::GetAttributes (const STRING& FieldName, PATTRLIST AttributesBuffer) const
{
  size_t x = Lookup(FieldName);
  if (x)
    {
      // Found it
      *AttributesBuffer = *(Table[x-1].GetAttributesPtr ());
      return true;
    }
  // Not found
  return false;
}


static int DfdtCompare (const void *p1, const void *p2)
{
  return ((DFD *) p1)->GetFieldName().FieldCmp (((DFD *) p2)->GetFieldName());
}

void DFDT::Sort ()
{
  if (!Sorted)
    {
      QSORT (Table, TotalEntries, sizeof (Table[0]), DfdtCompare);
      Sorted = true;
    }
}

bool DFDT::GetEntry (const size_t Index, PDFD DfdRecord) const
{
  if ((Index > 0) && (Index <= TotalEntries))
    {
      *DfdRecord = Table[Index - 1];
      return true;
    }
  return false;
}

bool DFDT::GetDfdRecord (const STRING& FieldName, PDFD DfdRecord) const
{
  const size_t x = Lookup (FieldName);
  if (x)
    {
      *DfdRecord = Table[x - 1];
      return true;
    }
  // ER
  return false;
}

bool DFDT::Expand ()
{
  return Resize (GROWTH(TotalEntries));
}

void DFDT::CleanUp ()
{
  Resize (TotalEntries);
}

void DFDT::Clear()
{
  Sorted = true;
  if (TotalEntries)
    Changed = true;
  TotalEntries = 0;
}

void DFDT::Empty()
{
  Sorted = true;
  Changed = false;
  TotalEntries = 0;
  MaxEntries = 0;
  if (Table) delete[]Table;
}


bool DFDT::Resize (const size_t Entries)
{
  if (Entries != MaxEntries)
    {
      DFD *OldTable = Table;
      try {
	Table = new DFD[Entries];
      } catch (...) {
	message_log (LOG_ERRNO, "DFDT:Resize from %u to %u elements failed!",
		(unsigned)MaxEntries, (unsigned)Entries);
	Table = OldTable;
	return false;
      }
      MaxEntries = Entries;
      TotalEntries = (Entries >= TotalEntries) ? TotalEntries : Entries;
      for (size_t i = 0; i < TotalEntries; i++)
	Table[i] = OldTable[i];
      if (OldTable) delete[]OldTable;
    }
  return true;
}

#if 0
HASH *GetFieldTypes()
{
    {
      ATTRLIST Attrlist;
for (size_t i=0;i<TotalEntries;i++)
    {
      Table[i].GetAttributes(&Attrlist);
      FieldTypes->AddEntry( AttrList.AttrGetFieldName(),
        AttrList.AttrGetFieldType() );
    }
}
#endif


STRING DFDT::GetFileName(IDBOBJ* DbParent, const STRING& FieldName)
{
  if (DbParent)
    {
      size_t i = Lookup(FieldName);
      if (i)
	return DbParent->ComposeDbFn (Table[i-1].GetFileNumber());
    }
  return NulString;
}


bool DFDT::KillAll(IDBOBJ* DbParent)
{
  STRING      s;
  bool result = true;

  // Retire each field's derived vector namespace once, before deleting
  // its coordinate files. A previous interrupted rebuild may already
  // have removed the bare field file, so do not depend on its existence.
  for (size_t i = 0; i < TotalEntries; i++)
    {
      s = DbParent->ComposeDbFn (Table[i].GetFileNumber());
#ifdef VECTOR_INDEX
      extern bool RemoveEmbeddingIndexFile(const STRING&);
      if (!RemoveEmbeddingIndexFile(s))
#else
      std::error_code ec;
      bool vector_namespace = false;
      for (const char* suffix : {".hare", ".hix", ".obn"})
        {
          const auto status = std::filesystem::symlink_status((s + suffix).c_str(), ec);
          if (status.type() != std::filesystem::file_type::not_found)
            {
              vector_namespace = true;
              break;
            }
        }
      if (vector_namespace)
#endif
        {
          message_log(LOG_ERROR, "Cannot retire vector namespace '%s' for re-index; rebuild aborted.", s.c_str());
          return false;
        }
    }

  for (size_t i = 0; i < TotalEntries; i++)
    {
      s = DbParent->ComposeDbFn (Table[i].GetFileNumber());
      if (FileExists(s))
	{
	  if (UnlinkFile (s) == -1)
	    {
	      STRING bak(s + "~");
	      if (RenameFile(s, bak) == 0)
		{
		  AddtoGarbageFileList(bak);
		}
	      else if (EraseFileContents(s) != 0) // Zap contents
		{
		  message_log (LOG_FATAL|LOG_ERRNO, "Can't remove/erase '%s' (%s index) contents for re-index!",
			s.c_str(), Table[i].GetFieldName().c_str());
		  result = false;
		}
	    }
	  // Zap also the object tables
	  // C++26 reflection will make this cleaner.. But for now
	  // we need to walk though assuming no holes in the enum
	  for (int j= FIELDTYPE::text; j< FIELDTYPE::__last; j++)
	    {
	      const FIELDTYPE ft ((BYTE)j);
	      if (!ft.Ok())
	        break;
	      // Vector sidecars have already been retired as a namespace.
	      // The image placeholder also advertises the common offset suffix.
	      if (ft == FIELDTYPE::db_hnsw || ft == FIELDTYPE::db_hnsw2 ||
	          ft == FIELDTYPE::db_hnsw3 || ft == FIELDTYPE::db_hnsw_raw ||
	          ft == FIELDTYPE::db_image)
	        continue;
	      const char *dt = ft.datatype();
	      if (dt && *dt)
		{
		  const STRING sx ( s + ft.datatype() );
		  if (FileExists(sx) && UnlinkFile(sx) == -1)
		    {
		      STRING bak (sx + "~");
		      if (RenameFile(sx, bak) == 0)
			{
			  AddtoGarbageFileList(bak);
			}
		      else if (EraseFileContents(sx) != 0) // Zap contents
			{
			  message_log (LOG_FATAL|LOG_ERRNO, "Can't remove/erase '%s' (%s %s index) contents for re-index!",
				sx.c_str(), Table[i].GetFieldName().c_str(), ft.c_str());
			  result = false;
			}
		    }
		}
	    }
	}
    }
  if (!result) return false; // Preserve field identities for a retry.
  TotalEntries = 0;

  s = DbParent->ComposeDbFn (DbExtDfd) +  FcCacheExtension;
  if (FileExists(s) && UnlinkFile (s) == -1)
    message_log(LOG_ERROR|LOG_ERRNO, "Can't remove '%s' (field range cache)", s.c_str());

  // Added 26 Feb 2004. Need to get rid of the old table
  if (Table)
    {
      delete[]Table;
      Table = MaxEntries ? new DFD[MaxEntries] : NULL;
    }
  return result;
}

int DFDT::Roots(STRLIST *ListPtr) const
{
  size_t     count = 0;
  for (size_t i=0; i<TotalEntries; i++)
    {
      const char Seps[] = "\\/|:";
      STRING     fn;
      size_t     len;

      len = (fn = Table[i].GetFieldName()).GetLength();
      for (size_t j = 0; Seps[j]; j++)
	{
	  if (fn.Search(Seps[j]) == len)
	    {
	      if (ListPtr) ListPtr->AddEntry(fn);
	      count++;
	      break;
	    }
	}
    }
  return count;
}

STRING DFDT::FirstRoot() const
{
  STRLIST List;
  if (Roots(&List) == 0)
    return NulString;
  return List.Next()->Value(); // Head
}

size_t DFDT::FieldExists(const STRING& FieldName) const
{
  return FieldExists(FieldName, NULL);
}

size_t DFDT::FieldExists(const STRING& FieldName, STRING *Ptr) const
{
  STRING       pattern(FieldName);
  size_t       i;

//cerr << "Looking up to see if the field exists..." << endl;

  if (!pattern.IsPlain())
    {
      STRING       fld;
      size_t       count = 0;

      // Field names are uppercase
      // pattern.ToUpper();
      // pattern.Replace("\\", "/");
      for (i=0; i<TotalEntries; i++)
	{
	  if ((fld = GetFieldName(i+1)).GetLength())
	    {
	      //fld.Replace("\\", "/");
	      if (FIELD_WILD_MATCH(pattern, fld))
		{
		  if (Ptr) *Ptr = fld;
		  count++;
		}
	    }
	}
//cerr << "MATCH " << count << endl;

       // Do we want to let not plain characters pass through as
       // field names???
       //
       // if (count)
	       return count;
     }

//cerr << "Lookup " << FieldName << endl;

  if ((i = Lookup(FieldName)) > 0)
    {
      if (Ptr) *Ptr = Table[i-1].GetFieldName();
      return 1;
    }
  return 0;
}


size_t DFDT::NumericFieldExists(const STRING& FieldName, STRING *Ptr) const
{
  STRING       pattern(FieldName);
  size_t       i;

  if (!pattern.IsPlain())
    {
      STRING       fld;
      size_t       count = 0;
          
      // Field names are uppercase
      //pattern.ToUpper();
      //pattern.Replace("\\", "/");
      for (i=0; i<TotalEntries; i++)
        {
          if ((fld = Table[i].GetFieldName()).GetLength() && Table[i].GetFieldType().IsNumeric())
            {
              //fld.Replace("\\", "/");
              if (FIELD_WILD_MATCH(pattern, fld))
		{
		  if (Ptr) *Ptr = fld;
		  count++;
                }
            }
        }
       return count;
     }
  if ((i = Lookup(FieldName)) > 0 && Table[i-1].GetFieldType().IsNumeric())
    {
      if (Ptr) *Ptr = Table[i-1].GetFieldName();
      return 1;
    }
  return 0;
}

size_t DFDT::DateFieldExists(const STRING& FieldName, STRING *Ptr) const
{
  return TypeFieldExists(FIELDTYPE::date, FieldName, Ptr);
}


size_t DFDT::TypeFieldExists(const FIELDTYPE& Ft, const STRING& FieldName, STRING *Ptr) const
{
  STRING       pattern(FieldName);
  size_t       i;

  if (!pattern.IsPlain())
    {
      STRING       fld;
      size_t       count = 0;
  
      // Field names are uppercase
      //pattern.ToUpper();
      //pattern.Replace("\\", "/");
      for (i=0; i<TotalEntries; i++)
        {
          if ((fld = Table[i].GetFieldName()).GetLength() && Table[i].GetFieldType() == Ft)
            {
	      //fld.Replace("\\", "/");
              if (FIELD_WILD_MATCH(pattern, fld))
                {
                  if (Ptr) *Ptr = fld;
                  count++;
                }
            }
        }
       return count;
     }
  if ((i = Lookup(FieldName)) > 0 && Table[i-1].GetFieldType() == Ft)
    {
      if (Ptr) *Ptr = Table[i-1].GetFieldName();
      return 1;
    }

   // Not a match
   // cerr << "Fieldtype = " << Table[i-1].GetFieldType() << endl;

  return 0;
}

#if 0

size_t DFDT::GetFieldEntryCount( IDBOBJ* DbParent, const STRING& FieldName) const
{
  if (DbParent == NULL || FieldName.IsEmpty())
    return 0;

  const INT FileNumber = GetFileNumber(FieldName);

  if (FileNumber <= 0)
    return 0;

  return GetFieldEntryCount(DbParent, FileNumber);
}

size_t DFDT::GetFieldEntryCount( IDBOBJ* DbParent, const INT FileNumber) const
{
  if (DbParent == NULL || FileNumber <= 0)
    return 0;

  const STRING FileName = DbParent->ComposeDbFn(FileNumber);

  if (!FileExists(FileName))
    return 0;

  const off_t FileSize = GetFileSize(FileName);

  if (FileSize <= 0)
    return 0;

  const size_t HeaderSize = FieldCoordinateHeaderSize(FileName);

  if (static_cast<size_t>(FileSize) < HeaderSize)
    return 0;

  const size_t PayloadSize = static_cast<size_t>(FileSize) - HeaderSize;

  if ((PayloadSize % sizeof(FC)) != 0) {
    message_log(
        LOG_WARN,
        "Field coordinate file '%s' has an invalid size",
        FileName.c_str());

    return 0;
  }
  return PayloadSize / sizeof(FC);
}
#endif


DFDT::~DFDT ()
{
  if (Table)
    delete[]Table;
}


STRING DFDT::GetFieldNameByFileNumber(uint16_t n) const
{
   if (n >0  &&  n <= TotalEntries) {
    for (size_t i = 0; i < TotalEntries; ++i)
        if (Table[i].GetFileNumber() == n) {
            return Table[i].GetFieldName();
	}
     message_log(LOG_ERROR, "Filenumber %d not found. DFDT corrupt?", (int)n);
   }
  return NulString;
}

FIELD_PATH DFDT::GetFieldPath(uint16_t FileNumber) const
{
  if (FileNumber == 0 || FileNumber > TotalEntries)
    return FIELD_PATH();

  const STRING FieldName =
      GetFieldNameByFileNumber(FileNumber);

  if (FieldName.IsEmpty())
    return FIELD_PATH();

  return GetFieldPath(FieldName);
}

FIELD_PATH DFDT::GetFieldPath(const STRING& FieldName) const
{
  FIELD_PATH Path;

  const INT FileNumber = GetFileNumber(FieldName);

  if (FileNumber <= 0)
    return Path;

  Path.push_back((uint16_t)FileNumber);

  //
  // Work with the canonical name stored in the DFDT.
  //
  STRING Current =
      GetFieldNameByFileNumber((uint16_t)FileNumber);

  static const char Separators[] = "\\/|:";

  while (!Current.IsEmpty())
    {
      const char  *s   = Current.c_str();
      const size_t len = Current.GetLength();

      INT ParentNumber = 0;

      //
      // Walk backwards.  The first prefix which is itself
      // a defined field is our immediate ancestor.
      //
      for (size_t i = len; i > 0; --i)
        {
          const size_t pos = i - 1;
          const char   ch  = s[pos];

          if (strchr(Separators, ch) == NULL)
            continue;

          if (pos == 0)
            continue;

          const STRING ParentName(s, pos);

          ParentNumber = GetFileNumber(ParentName);

          if (ParentNumber > 0)
            break;
        }

      if (ParentNumber <= 0)
        break;

      //
      // Defensive guard. A proper prefix should obviously never
      // resolve back to the same field.
      //
      if ((uint16_t)ParentNumber == Path.back())
        {
          message_log(LOG_ERROR,
              "DFDT path loop for field '%s'",
              Current.c_str());
          break;
        }

      Path.push_back((uint16_t)ParentNumber);

      Current =
          GetFieldNameByFileNumber((uint16_t)ParentNumber);
    }

  return Path;
}

bool DFDT::SaveFcRanges(const STRING& FileName)
{
  // Nothing to save
  if (FcRanges.size() == 0) return true;

  PFILE fp = FileName.Fopen("wb");
  if (fp == NULL)
    return false;

  putObjID(objDFDTRANGE, fp);
  ::Write((BYTE)1, fp);                 // version


  size_t validCount = 0;
  for (size_t n = 0; n < TotalEntries; n++) {
    const INT fileNumber = Table[n].GetFileNumber();

    if (fileNumber > 0 &&
        (size_t)fileNumber < FcRanges.size() &&
        FcRanges[fileNumber].Valid)
      validCount++;
  }
  ::Write((UINT2)validCount, fp);

  for (size_t n = 0; n < TotalEntries; n++) {
    const INT fileNumber = Table[n].GetFileNumber();

    if (fileNumber > 0 &&
        (size_t)fileNumber < FcRanges.size() &&
        FcRanges[fileNumber].Valid)
      {
        ::Write((INT2)fileNumber, fp);
        FcRanges[fileNumber].Fc.Write(fp);
      }
  }

  const bool result = (ferror(fp) == 0);
  fclose(fp);

  if (result)
    FcRangesChanged = false;

  return result;
}

bool DFDT::LoadFcRanges(const STRING& FileName)
{
  ClearFcRanges();

  PFILE fp = FileName.Fopen("rb");
  if (fp == NULL)
    return false;

  bool ok = false;

  do {
    if (getObjID(fp) != objDFDTRANGE)
      break;

    BYTE version;
    ::Read(&version, fp);

    if (version != 1)
      break;

    UINT2 count;
    ::Read(&count, fp);

    // Cannot have more cached fields than DFDs.
    if (count > TotalEntries)
      break;

    for (size_t i = 0; i < count; i++)
      {
        INT2 fileNumber;
        ::Read(&fileNumber, fp);

        if (fileNumber <= 0)
          {
            ClearFcRanges();
            fclose(fp);
            return false;
          }

        // Make sure this FileNumber actually belongs to this DFDT.
        bool found = false;
        for (size_t x = 0; x < TotalEntries; x++)
          {
            if (Table[x].GetFileNumber() == fileNumber)
              {
                found = true;
                break;
              }
          }

        if (!found)
          {
            ClearFcRanges();
            fclose(fp);
            return false;
          }

        FC fc;
        if (!fc.Read(fp))
          {
            ClearFcRanges();
            fclose(fp);
            return false;
          }

        if ((size_t)fileNumber >= FcRanges.size())
          FcRanges.resize(fileNumber + 1);

        FcRanges[fileNumber].Fc    = fc;
        FcRanges[fileNumber].Valid = true;
      }

    if (ferror(fp))
      break;

    ok = true;

  } while (0);

  fclose(fp);

  if (!ok) ClearFcRanges();

  FcRangesChanged = false;
  return ok;
}


void DFDT::ClearFcRanges(bool markChanged)
{
  FcRanges.clear();
  FcRangesChanged = markChanged;
  ++FcRangeRevision;
}

bool DFDT::GetFcRange(INT FileNumber, FC *RangePtr) const
{
  if (RangePtr == NULL ||
      FileNumber <= 0 ||
      (size_t)FileNumber >= FcRanges.size())
    return false;

  const DFD_FC_RANGE& entry = FcRanges[FileNumber];

  if (!entry.Valid)
    return false;

  *RangePtr = entry.Fc;
  return true;
}


bool DFDT::InvalidateFcRanges(const STRING& FileName)
{
  ClearFcRanges(false);

  const STRING CacheFile = FileName + FcCacheExtension;

  if (!FileExists(CacheFile))
    return true;

  return CacheFile.Unlink() != -1;
}
