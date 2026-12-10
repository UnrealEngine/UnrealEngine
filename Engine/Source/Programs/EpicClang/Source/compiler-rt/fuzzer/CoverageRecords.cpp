// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Loading the seed corpus from coverage records, which -coverage_records names.
//
// A records file is text. Its first line is
//
//   libfuzzer-coverage-records 1 value_profile=<0|1>
//
// where 1 is the format version and value_profile says whether the run that
// recorded the features used -use_value_profile=1. Every other line is one
// record, with three fields separated by tabs.
//
//   <SHA-1 hex of the input> <features> <PCs>
//
// Features and PCs are decimal numbers separated by single spaces, as a merge
// writes them on its control file's FT and COV lines, and either may be empty.
// Every line, the last included, ends with a line feed.
// A record only needs to hold what its input covers that inputs recorded
// before it don't, as a merge's control file does. That holds only while the
// inputs recorded before it are loaded too, so the records suit a whole corpus
// and not a sample of it.
//
// When the seed corpus is loaded, an input whose content has a record takes
// its features and PCs from the record instead of being run, and every other
// input runs as usual. In fork mode the parent does the same before the merge
// with which it loads the seed corpus, and merges only the inputs without a
// record. A file that can't be read, has a feature or PC out of this binary's
// range, or was recorded without value profile when this run uses it, is
// ignored as a whole, with a warning, so the corpus is then loaded by running
// every input.

#include "FuzzerCorpus.h"
#include "FuzzerFork.h"
#include "FuzzerIO.h"
#include "FuzzerInternal.h"
#include "FuzzerSHA1.h"
#include "FuzzerTracePC.h"
#include "FuzzerUtil.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace fuzzer {

namespace {

const char kCoverageRecordsHeader[] = "libfuzzer-coverage-records";
const char kCoverageRecordsVersion[] = "1";

// The largest input the seed loaders run whole when no -max_len is given.
const size_t kMaxSaneLen = 1 << 20;

// Limits that keep the memory a records file can make libFuzzer use well
// below its RSS limit, so that a file past them is ignored with a warning
// rather than ending the run as out of memory.
const size_t kMaxValuesPerRecord = 4 << 20;
const size_t kMaxLineBytes = 2 * kMaxValuesPerRecord * 11 + 128;
const size_t kMaxValues = 64 << 20;
const size_t kMaxRecords = 10 << 20;

// Reads the next line of IF into Line, without its line feed. Returns End at
// the end of the file, Unterminated for a last line without a line feed,
// which a file cut short has, and TooLong, having read MaxBytes of it, for a
// line longer than that.
enum class LineResult { Line, End, Unterminated, TooLong };
LineResult ReadLine(std::istream &IF, std::string &Line, size_t MaxBytes) {
  Line.clear();
  std::streambuf *Buf = IF.rdbuf();
  for (;;) {
    int C = Buf->sbumpc();
    if (C == std::char_traits<char>::eof())
      return Line.empty() ? LineResult::End : LineResult::Unterminated;
    if (C == '\n')
      return LineResult::Line;
    if (Line.size() == MaxBytes)
      return LineResult::TooLong;
    Line.push_back(static_cast<char>(C));
  }
}

// Parses the decimal numbers in [Begin, End), which are separated by single
// spaces, and appends them to Out. Returns false when the range holds
// anything else, a number that doesn't fit in 32 bits, or would take Out past
// MaxSize numbers.
bool ParseNumbers(const char *Begin, const char *End,
                  std::vector<uint32_t> &Out, size_t MaxSize) {
  const char *P = Begin;
  while (P < End) {
    if (Out.size() == MaxSize)
      return false;
    uint64_t Value = 0;
    const char *Start = P;
    for (; P < End && *P >= '0' && *P <= '9'; P++) {
      Value = Value * 10 + static_cast<uint64_t>(*P - '0');
      if (Value > UINT32_MAX)
        return false;
    }
    if (P == Start)
      return false;
    Out.push_back(static_cast<uint32_t>(Value));
    if (P < End) {
      if (*P != ' ' || P + 1 == End)
        return false;
      P++;
    }
  }
  return true;
}

// Returns how many stack depth features TracePC::CollectFeatures can produce.
// This is one more than the step function there gives the largest stack
// offset, and the function must match it.
size_t NumStackDepthFeatures() {
  auto StackDepthStepFunction = [](size_t A) -> size_t {
    if (!A)
      return A;
    auto Log2 = Log(A);
    if (Log2 < 3)
      return A;
    Log2 -= 3;
    return (Log2 + 1) * 8 + ((A >> Log2) & 7);
  };
  return StackDepthStepFunction(std::numeric_limits<size_t>::max()) + 1;
}

bool IsSha1Hex(const std::string &S) {
  if (S.size() != 2 * kSHA1NumBytes)
    return false;
  for (char C : S)
    if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f')))
      return false;
  return true;
}

} // namespace

// The records of one file. The features and PCs of every record are kept in
// one array, and each record names its slice of it.
struct CoverageRecordTable {
  struct Record {
    size_t Begin;
    uint32_t NumFeatures;
    uint32_t NumPCs;
  };
  std::unordered_map<std::string, Record> Records;
  std::vector<uint32_t> Values;
  size_t NumUsed = 0;

  const Record *Find(const std::string &Key) const {
    auto It = Records.find(Key);
    return It == Records.end() ? nullptr : &It->second;
  }
};

size_t TracePC::NumCounterFeatures() const {
  size_t N = 0;
  for (size_t i = 0; i < NumModules; i++)
    for (size_t r = 0; r < Modules[i].NumRegions; r++)
      if (Modules[i].Regions[r].Enabled)
        N += 8 * static_cast<size_t>(Modules[i].Regions[r].Stop -
                                     Modules[i].Regions[r].Start);
  return N + 8 * static_cast<size_t>(ExtraCountersEnd() - ExtraCountersBegin());
}

size_t TracePC::NumValueProfileFeatures() const {
  return ValueProfileMap.SizeInBits();
}

size_t TracePC::NumPCs() const { return NumPCsInPCTables; }

void TracePC::ObservePCAtIdx(uintptr_t Idx) {
  const PCTableEntry *TE = PCTableEntryByIdx(Idx);
  if (!TE)
    return;
  if (ObservedPCs.insert(TE).second && PcIsFuncEntry(TE))
    ++ObservedFuncs[TE->PC];
}

// Reads the file that -coverage_records names, and returns its records, or
// null when there is no such flag or the records can't be used, in which case
// it says why.
static CoverageRecordTable *ReadCoverageRecords(const FuzzingOptions &Options) {
  const std::string &Path = Options.CoverageRecords;
  if (Path.empty())
    return nullptr;
  auto Ignore = [&](const char *Why) -> CoverageRecordTable * {
    Printf("WARNING: -coverage_records: ignoring '%s': %s\n", Path.c_str(),
           Why);
    return nullptr;
  };
  // These options need every input of the seed corpus to run.
  if (!Options.UseCounters)
    return Ignore("it needs -use_counters=1");
  if (!Options.FocusFunction.empty() || !Options.DataFlowTrace.empty())
    return Ignore("it can't be used with -focus_function or -data_flow_trace");
  if (!Options.FeaturesDir.empty() || !Options.MutationGraphFile.empty())
    return Ignore("it can't be used with -features_dir or -mutation_graph_file");
  if (!Options.ExitOnSrcPos.empty() || !Options.ExitOnItem.empty())
    return Ignore("it can't be used with -exit_on_src_pos or -exit_on_item");
  if (!TPC.NumPCs())
    return Ignore("this binary has no PC table");

  std::ifstream IF(Path, std::ios::binary);
  std::string Line;
  if (!IF || ReadLine(IF, Line, 1024) != LineResult::Line)
    return Ignore("it can't be read");
  if (!Line.empty() && Line.back() == '\r')
    Line.pop_back();

  // The header is the format's name and version, then name=value pairs.
  bool RecordedWithValueProfile = false;
  bool HasValueProfile = false;
  {
    std::vector<std::string> Words;
    size_t Start = 0;
    while (Start <= Line.size()) {
      size_t End = Line.find(' ', Start);
      if (End == std::string::npos)
        End = Line.size();
      Words.push_back(Line.substr(Start, End - Start));
      Start = End + 1;
    }
    if (Words.size() < 2 || Words[0] != kCoverageRecordsHeader)
      return Ignore("it isn't a coverage records file");
    if (Words[1] != kCoverageRecordsVersion)
      return Ignore("its version isn't supported");
    for (size_t i = 2; i < Words.size(); i++) {
      if (Words[i] == "value_profile=0" || Words[i] == "value_profile=1") {
        HasValueProfile = true;
        RecordedWithValueProfile = Words[i] == "value_profile=1";
      }
    }
  }
  if (!HasValueProfile)
    return Ignore("its header doesn't say whether value profile was used");
  if (Options.UseValueProfile && !RecordedWithValueProfile)
    return Ignore("it was recorded without value profile, which this run uses");

  // TracePC::CollectFeatures numbers the counter features first, then the
  // value profile features when value profile is on, and then the stack depth
  // features, so where the stack depth features start depends on whether
  // value profile was on. A record's value profile features are dropped when
  // this run doesn't use value profile, because the run never produces them,
  // and its stack depth features are moved to where this run numbers them.
  const size_t CounterEnd = TPC.NumCounterFeatures();
  const size_t NumValueProfile = TPC.NumValueProfileFeatures();
  const size_t RecordedStackBegin =
      CounterEnd + (RecordedWithValueProfile ? NumValueProfile : 0);
  const size_t RecordedStackEnd = RecordedStackBegin + NumStackDepthFeatures();
  const size_t RunStackBegin =
      CounterEnd + (Options.UseValueProfile ? NumValueProfile : 0);
  const size_t NumPCs = TPC.NumPCs();

  auto *Table = new CoverageRecordTable;
  // A value takes at least two bytes of the file, and usually about six, so
  // this spares most of the array's regrowth without reserving much more
  // than the records need.
  Table->Values.reserve(std::min(FileSize(Path) / 6, kMaxValues));
  std::vector<uint32_t> Features, PCs;
  size_t LineNumber = 1;
  const char *Error = nullptr;
  while (!Error) {
    LineResult Read = ReadLine(IF, Line, kMaxLineBytes);
    if (Read == LineResult::End)
      break;
    LineNumber++;
    if (Read == LineResult::TooLong) {
      Error = "a record is too long";
      break;
    }
    if (Read == LineResult::Unterminated) {
      Error = "the last record has no line feed, so the file may be cut short";
      break;
    }
    if (!Line.empty() && Line.back() == '\r')
      Line.pop_back();
    size_t Tab1 = Line.find('\t');
    size_t Tab2 = Tab1 == std::string::npos ? Tab1 : Line.find('\t', Tab1 + 1);
    if (Tab2 == std::string::npos ||
        Line.find('\t', Tab2 + 1) != std::string::npos) {
      Error = "a record doesn't have three fields";
      break;
    }
    if (Tab1 != 2 * kSHA1NumBytes || !IsSha1Hex(Line.substr(0, Tab1))) {
      Error = "a record's key isn't a SHA-1";
      break;
    }
    if (Table->Records.size() == kMaxRecords) {
      Error = "the file has too many records";
      break;
    }
    Features.clear();
    PCs.clear();
    const char *Data = Line.data();
    if (!ParseNumbers(Data + Tab1 + 1, Data + Tab2, Features,
                      kMaxValuesPerRecord) ||
        !ParseNumbers(Data + Tab2 + 1, Data + Line.size(), PCs,
                      kMaxValuesPerRecord - Features.size())) {
      Error = Features.size() + PCs.size() == kMaxValuesPerRecord
                  ? "a record has too many features and PCs"
                  : "a record's features or PCs aren't numbers";
      break;
    }
    if (Table->Values.size() + Features.size() + PCs.size() > kMaxValues) {
      Error = "the file has too many features and PCs";
      break;
    }
    CoverageRecordTable::Record R = {Table->Values.size(), 0,
                                     static_cast<uint32_t>(PCs.size())};
    for (uint32_t F : Features) {
      size_t Feature = F;
      if (Feature >= RecordedStackEnd) {
        Error = "a record has a feature that this binary doesn't have";
        break;
      }
      if (Feature >= RecordedStackBegin)
        Feature = RunStackBegin + (Feature - RecordedStackBegin);
      else if (Feature >= CounterEnd && !Options.UseValueProfile)
        continue;
      Table->Values.push_back(static_cast<uint32_t>(Feature));
      R.NumFeatures++;
    }
    for (size_t i = 0; !Error && i < PCs.size(); i++) {
      if (PCs[i] >= NumPCs)
        Error = "a record has a PC that this binary doesn't have";
      else
        Table->Values.push_back(PCs[i]);
    }
    if (!Error && !Table->Records.emplace(Line.substr(0, Tab1), R).second)
      Error = "two records have the same key";
  }
  if (!Error && IF.bad())
    Error = "it can't be read";
  if (Error) {
    Printf("WARNING: -coverage_records: ignoring '%s': line %zd: %s\n",
           Path.c_str(), LineNumber, Error);
    delete Table;
    return nullptr;
  }
  Printf("INFO: -coverage_records: loaded %zd records from '%s'\n",
         Table->Records.size(), Path.c_str());
  return Table;
}

static void PrintCoverageRecordsUse(const CoverageRecordTable &Table,
                                    size_t NumFiles) {
  Printf("INFO: -coverage_records: took the coverage of %zd of %zd seed "
         "inputs from records\n",
         Table.NumUsed, NumFiles);
}

void Fuzzer::LoadCoverageRecords() {
  CoverageRecords = ReadCoverageRecords(Options);
}

bool Fuzzer::AddFromCoverageRecord(const Unit &U) {
  if (!CoverageRecords || U.empty())
    return false;
  const CoverageRecordTable::Record *R = CoverageRecords->Find(Hash(U));
  if (!R)
    return false;
  const uint32_t *Features = CoverageRecords->Values.data() + R->Begin;
  const uint32_t *PCs = Features + R->NumFeatures;

  // This is what RunOne does with the features of an input it has run.
  UniqFeatureSetTmp.clear();
  size_t NumUpdatesBefore = Corpus.NumFeatureUpdates();
  for (uint32_t i = 0; i < R->NumFeatures; i++) {
    if (Corpus.AddFeature(Features[i], static_cast<uint32_t>(U.size()),
                          Options.Shrink))
      UniqFeatureSetTmp.push_back(Features[i]);
    if (Options.Entropic)
      Corpus.UpdateFeatureFrequency(nullptr, Features[i]);
  }
  for (uint32_t i = 0; i < R->NumPCs; i++)
    TPC.ObservePCAtIdx(PCs[i]);
  size_t NumNewFeatures = Corpus.NumFeatureUpdates() - NumUpdatesBefore;
  if (NumNewFeatures || Options.KeepSeed)
    Corpus.AddToCorpus(U, NumNewFeatures, /*MayDeleteFile=*/false,
                       /*HasFocusFunction=*/false,
                       /*NeverReduce=*/Options.KeepSeed,
                       /*TimeOfUnit=*/std::chrono::microseconds(0),
                       UniqFeatureSetTmp, DFT, /*BaseII=*/nullptr);
  CoverageRecords->NumUsed++;
  return true;
}

void Fuzzer::ReleaseCoverageRecords(size_t NumFiles) {
  if (!CoverageRecords)
    return;
  PrintCoverageRecordsUse(*CoverageRecords, NumFiles);
  delete CoverageRecords;
  CoverageRecords = nullptr;
}

void TakeSeedsFromCoverageRecords(const FuzzingOptions &Options,
                                  std::vector<SizedFile> *Seeds,
                                  std::vector<std::string> *Files,
                                  std::set<uint32_t> *Features,
                                  std::set<uint32_t> *Cov) {
  CoverageRecordTable *Table = ReadCoverageRecords(Options);
  if (!Table)
    return;
  // An input longer than this is cut short when a merge runs it, so a record
  // of its whole content isn't what the merge would find.
  const size_t MaxLen = Options.MaxLen ? Options.MaxLen : kMaxSaneLen;
  const size_t NumFiles = Seeds->size();
  std::vector<SizedFile> Left;
  // Seeds is sorted smallest first, the order in which a merge keeps an input
  // that adds features.
  for (const SizedFile &SF : *Seeds) {
    const CoverageRecordTable::Record *R = nullptr;
    if (SF.Size && SF.Size <= MaxLen) {
      Unit U = FileToVector(SF.File, MaxLen, /*ExitOnError=*/false);
      if (U.size() == SF.Size)
        R = Table->Find(Hash(U));
    }
    if (!R) {
      Left.push_back(SF);
      continue;
    }
    const uint32_t *Values = Table->Values.data() + R->Begin;
    bool AddsFeatures = false;
    for (uint32_t i = 0; i < R->NumFeatures; i++)
      AddsFeatures |= Features->insert(Values[i]).second;
    Cov->insert(Values + R->NumFeatures,
                Values + R->NumFeatures + R->NumPCs);
    if (AddsFeatures)
      Files->push_back(SF.File);
    Table->NumUsed++;
  }
  Seeds->swap(Left);
  PrintCoverageRecordsUse(*Table, NumFiles);
  delete Table;
}

void SortSeedsBySize(const std::vector<SizedFile> &Seeds,
                     std::vector<std::string> *Files) {
  std::unordered_map<std::string, size_t> Sizes;
  for (const SizedFile &SF : Seeds)
    Sizes.emplace(SF.File, SF.Size);
  std::stable_sort(Files->begin(), Files->end(),
                   [&](const std::string &A, const std::string &B) {
                     return Sizes[A] < Sizes[B];
                   });
}

} // namespace fuzzer
