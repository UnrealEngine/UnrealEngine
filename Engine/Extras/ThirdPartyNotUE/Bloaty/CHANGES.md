# Change Log

## Epic Games additions

* **Windows PE/PDB support:** Bloaty reads PE CodeView/RSDS information and uses
  SymsLib to read MSF 7 PDBs, enabling `symbols` and `compileunits` attribution
  from a matching PDB.  PDBs are debug inputs only and do not contribute their
  own bytes to size totals.  Pairing validates the RSDS GUID and DBI age, and
  the reader validates PE/PDB ranges and malformed CodeView records rather than
  misattributing them.
  * This is deliberately not universal PDB support: FASTLINK PDBs and PDBs
    with non-empty OMAP address-translation streams are rejected.
* **Windows build and performance:** `build.bat` builds with EpicClang, SymsLib,
  and mimalloc 3.3.2.
* **Output and robustness fixes:** `shortsymbols` handles Microsoft-decorated
  and readable PDB C++ names conservatively, display sizes retain two decimal
  places, and regex name extraction avoids unnecessary allocations.  DWARF
  range/compile-unit handling rejects tombstone or malformed addresses.
