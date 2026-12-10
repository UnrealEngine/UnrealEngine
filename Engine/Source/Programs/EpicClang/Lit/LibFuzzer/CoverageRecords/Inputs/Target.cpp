// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A fuzz target that prints each input it runs, so that a test can see which
// inputs of the seed corpus ran. In the inner process of the merge with which
// a fork's parent loads its seed corpus, it also appends each input to the
// file that the MERGE_RAN_LOG environment variable names. It tells that merge
// from the parent's later merges by its control file, which libFuzzer names
// merge.txt, so a change to that name needs a change here. Inputs that start
// with different letters cover different branches, and the comparison gives
// value profile features.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static volatile int Sink;
static FILE *MergeLog;

extern "C" int LLVMFuzzerInitialize(int *Argc, char ***Argv) {
  const char *Path = getenv("MERGE_RAN_LOG");
  if (!Path)
    return 0;
  const char Flag[] = "-merge_control_file=";
  const char Name[] = "merge.txt";
  for (int i = 1; i < *Argc; i++) {
    const char *Arg = (*Argv)[i];
    size_t Len = strlen(Arg);
    if (strncmp(Arg, Flag, sizeof(Flag) - 1) == 0 && Len >= sizeof(Name) - 1 &&
        strcmp(Arg + Len - (sizeof(Name) - 1), Name) == 0)
      MergeLog = fopen(Path, "a");
  }
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size) {
  if (Size == 0)
    return 0;
  fprintf(stderr, "RAN %.*s\n", static_cast<int>(Size),
          reinterpret_cast<const char *>(Data));
  if (MergeLog) {
    fprintf(MergeLog, "RAN %.*s\n", static_cast<int>(Size),
            reinterpret_cast<const char *>(Data));
    fflush(MergeLog);
  }
  if (Data[0] == 'A')
    Sink = 1;
  else if (Data[0] == 'B')
    Sink = Size > 1 && Data[1] == 'B' ? 2 : 3;
  else if (Data[0] == 'C')
    Sink = 4;
  if (Size >= 4 && memcmp(Data, "CMP!", 4) == 0)
    Sink = 5;
  return 0;
}
