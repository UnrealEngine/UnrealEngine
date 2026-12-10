// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "VerseProfilingLibrary.h" // for event delegates

#include "Delegates/IDelegateInstance.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#if WITH_VERSE_VM
#include "VerseVM/VVMSamplingProfiler.h"
#endif

#include "VerseTestScriptCore.ProfUtils.gen.h"
#include "VerseTestScriptCore.ProfUtils.gen.ipp"

namespace verse {
namespace {
int64 ActiveProfiles = 0;
int64 StartedProfiles = 0;
int64 RetiredProfiles = 0;
FString GProfileTagLogString;
FProfileLocus GProfileLastLocus;
}

namespace ProfUtils {
FDelegateHandle BeginProfilingEventHandle;
FDelegateHandle EndProfilingEventHandle;

AUTORTFM_OPEN
void NotifyBeginProfileHandler()
{
    ++ActiveProfiles;
    ++StartedProfiles;
}

AUTORTFM_OPEN
void NotifyEndProfileHandler(const char* UserTag, double TimeInMs, const FProfileLocus& Locus)
{
    if (RetiredProfiles > 0)
    {
        GProfileTagLogString.AppendChar(TEXT(','));
    }

    --ActiveProfiles;
    ++RetiredProfiles;

    if (UserTag && UserTag[0] != '\0')
    {
        GProfileTagLogString.Append(UserTag);
    }

    GProfileLastLocus = Locus;

    // Process the filename a little because the code generator doesn't trim it in test cases.
    // We just want the file name on the end, so we'll trim off any directory information
    FUtf8StringView FileStrView = GProfileLastLocus.SnippetPath;
    int32 LastSlash = INDEX_NONE;
    if (FileStrView.FindLastChar(UTF8CHAR('/'), LastSlash))
    {
        GProfileLastLocus.SnippetPath = FileStrView.RightChop(LastSlash + 1);
    }
}

void Register()
{
    BeginProfilingEventHandle = FVerseProfilingDelegates::OnBeginProfilingEvent.AddStatic(NotifyBeginProfileHandler);
    EndProfilingEventHandle = FVerseProfilingDelegates::OnEndProfilingEvent.AddStatic(NotifyEndProfileHandler);
}

void Unregister()
{
    FVerseProfilingDelegates::OnBeginProfilingEvent.Remove(BeginProfilingEventHandle);
    FVerseProfilingDelegates::OnEndProfilingEvent.Remove(EndProfilingEventHandle);

    BeginProfilingEventHandle.Reset();
    EndProfilingEventHandle.Reset();
}

void Reset()
{
    UE_AUTORTFM_OPEN
    {
        ActiveProfiles = 0;
        StartedProfiles = 0;
        RetiredProfiles = 0;
        GProfileTagLogString.Empty();

        GProfileLastLocus.BeginRow = 0;
        GProfileLastLocus.BeginColumn = 0;
        GProfileLastLocus.EndRow = 0;
        GProfileLastLocus.EndColumn = 0;
        GProfileLastLocus.SnippetPath.Reset();
    };
}

AUTORTFM_OPEN
void NotifyBeginProfile()
{
    ++ActiveProfiles;
    ++StartedProfiles;
}

AUTORTFM_OPEN
void NotifyEndProfile(const char* UserTag, double profileTime)
{
    --ActiveProfiles;
    ++RetiredProfiles;

    GProfileTagLogString.AppendChar(TEXT(','));
    if (UserTag && UserTag[0] != '\0')
    {
        GProfileTagLogString.Append(UserTag ? UserTag : "");
    }
}

int64 GetNumActiveProfiles() { return ActiveProfiles; }

int64 GetNumStartedProfiles() { return StartedProfiles; }

int64 GetNumRetiredProfiles() { return RetiredProfiles; }

verse::string GetUserTagStr()
{
    return AutoRTFM::Open([] { return verse::string(GProfileTagLogString); });
}

verse::string GetLastProfileFile()
{
    return AutoRTFM::Open([] { return verse::string(GProfileLastLocus.SnippetPath); });
}

int64 GetLastProfileRow() { return GProfileLastLocus.BeginRow; }

void SpinMicroseconds(int64 Microseconds)
{
    UE_AUTORTFM_OPEN
    {
#if WITH_VERSE_VM
        if (!Verse::GetSamplingProfiler() || Microseconds <= 0)
        {
            return;
        }

        const uint64 SpinCycles = FPlatformTime::SecondsToCycles64(static_cast<double>(Microseconds) / 1'000'000.0);
        const uint64 EndCycles = FPlatformTime::Cycles64() + SpinCycles;
        while (FPlatformTime::Cycles64() < EndCycles)
        {
            FPlatformProcess::Yield();
        }
#endif
    };
}

} // ProfUtils
} // verse
