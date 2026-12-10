// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM

#include "TestSamplingProfiler.h"

#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"
#include "VerseVM/VVMSamplingProfiler.h"
#include "VerseVM/VVMSamplingProfilerSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogSamplingProfilerTest, Log, All);

// ===== Analyzer =====

// Lightweight analyzer that collects Verse sampling profiler trace events for
// verification.
class FSamplingProfilerTestAnalyzer : public UE::Trace::IAnalyzer
{
public:
    struct FDeclaredString
    {
        uint32 Id;
        FString Name;
        FString FilePath;
        uint32 Line = 0;
    };

    struct FBytecodeSample
    {
        uint64 Cycles;
        uint32 BytecodeOffset;
        uint32 Line;
        uint64 RunningSince;
        uint32 SleepGap; // cycles
        TArray<uint32> Callstack;
    };

    struct FNativeSample
    {
        uint64 Cycles;
        uint32 Line;
        uint64 RunningSince;
        uint32 SleepGap; // cycles
        // Cycles of the sample traced before this one, of either kind; 0 for the first.
        uint64 PreviousCycles;
        TArray<uint32> Callstack;
    };

    struct FSamplerSettings
    {
        uint64 Cycles;
        uint32 IntervalMicroseconds;
        uint8 JitterPercent;
        bool bPreciseTiming;
    };

    TArray<FDeclaredString> DeclaredStrings;
    TArray<FBytecodeSample> BytecodeSamples;
    TArray<FNativeSample> NativeSamples;
    TArray<FSamplerSettings> SamplerSettings;
    TMap<uint32, FString> StringIdToName;
    uint64 LastSampleCycles = 0;

    // IAnalyzer interface
    void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
    bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
    enum : uint16
    {
        RouteId_DeclareString,
        RouteId_BytecodeSample,
        RouteId_NativeSample,
        RouteId_SamplerSettings,
    };
};

void FSamplingProfilerTestAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
    auto& Builder = Context.InterfaceBuilder;
    Builder.RouteEvent(RouteId_DeclareString, "Verse", "DeclareString");
    Builder.RouteEvent(RouteId_BytecodeSample, "Verse", "BytecodeSample");
    Builder.RouteEvent(RouteId_NativeSample, "Verse", "NativeSample");
    Builder.RouteEvent(RouteId_SamplerSettings, "Verse", "SamplerSettings");
}

bool FSamplingProfilerTestAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
    const auto& EventData = Context.EventData;

    switch (RouteId)
    {
    case RouteId_DeclareString: {
        FDeclaredString Entry;
        Entry.Id = EventData.GetValue<uint32>("Id");
        EventData.GetString("Name", Entry.Name);
        EventData.GetString("FilePath", Entry.FilePath);
        Entry.Line = EventData.GetValue<uint32>("Line", 0);
        DeclaredStrings.Add(Entry);
        StringIdToName.Add(Entry.Id, Entry.Name);
        break;
    }
    case RouteId_BytecodeSample: {
        FBytecodeSample Sample;
        Sample.Cycles = EventData.GetValue<uint64>("Cycles");
        Sample.BytecodeOffset = EventData.GetValue<uint32>("BytecodeOffset");
        Sample.Line = EventData.GetValue<uint32>("Line");
        Sample.RunningSince = EventData.GetValue<uint64>("RunningSince");
        Sample.SleepGap = EventData.GetValue<uint32>("SleepGap");
        TArrayView<const uint32> Callstack = EventData.GetArrayView<uint32>("Callstack");
        Sample.Callstack.Append(Callstack.GetData(), Callstack.Num());
        LastSampleCycles = Sample.Cycles;
        BytecodeSamples.Add(MoveTemp(Sample));
        break;
    }
    case RouteId_NativeSample: {
        FNativeSample Sample;
        Sample.Cycles = EventData.GetValue<uint64>("Cycles");
        Sample.Line = EventData.GetValue<uint32>("Line");
        Sample.RunningSince = EventData.GetValue<uint64>("RunningSince");
        Sample.SleepGap = EventData.GetValue<uint32>("SleepGap");
        Sample.PreviousCycles = LastSampleCycles;
        TArrayView<const uint32> Callstack = EventData.GetArrayView<uint32>("Callstack");
        Sample.Callstack.Append(Callstack.GetData(), Callstack.Num());
        LastSampleCycles = Sample.Cycles;
        NativeSamples.Add(MoveTemp(Sample));
        break;
    }
    case RouteId_SamplerSettings: {
        FSamplerSettings Settings;
        Settings.Cycles = EventData.GetValue<uint64>("Cycles");
        Settings.IntervalMicroseconds = EventData.GetValue<uint32>("IntervalMicroseconds");
        Settings.JitterPercent = EventData.GetValue<uint8>("JitterPercent");
        Settings.bPreciseTiming = EventData.GetValue<uint8>("PreciseTiming") != 0;
        SamplerSettings.Add(Settings);
        break;
    }
    }
    return true;
}

// ===== Test Names =====

namespace TestNames {
// Structural
static constexpr const TCHAR* SamplesWereCollected = TEXT("Samples were collected");
static constexpr const TCHAR* StringDeclarationsExist = TEXT("String declarations exist");
static constexpr const TCHAR* StringIdsAreUnique = TEXT("String IDs are unique");
static constexpr const TCHAR* DeclaredKeysAreUnique = TEXT("Each name, file and line is declared under one id");
static constexpr const TCHAR* RedeclaredIdsKeepKey = TEXT("A re-declared id keeps its name, file and line");
static constexpr const TCHAR* AllCallstackIdsReferenceDeclared = TEXT("All callstack IDs reference declared strings");
static constexpr const TCHAR* AllSamplesHaveNonEmptyCallstacks = TEXT("All samples have non-empty callstacks");
static constexpr const TCHAR* NativeSamplesExist = TEXT("Native samples exist");
static constexpr const TCHAR* TracedFilePathsAreSanitized =
    TEXT("Traced file paths are package-relative or a bare file name");
static constexpr const TCHAR* DeclaredFilesHaveLines =
    TEXT("Declarations have a file exactly when they have a line: natives, package and module procedures and "
         "procedures without located ops have neither");
// Sampling
static constexpr const TCHAR* NonNativeLoopIncludesOuter =
    TEXT("Non-native loop (sync): inner samples include outer frame");
static constexpr const TCHAR* NativeLoopIncludesOuter = TEXT("Native loop (spawn): inner samples include outer frame");
static constexpr const TCHAR* NativeCallSampledAtReturn =
    TEXT("Native calls: samples are answered when the native function returns, in the same run as the sample before");
static constexpr const TCHAR* LongNativeCallCovered =
    TEXT("Native call longer than the sampling interval: each sample accounts for nearly the whole call");
static constexpr const TCHAR* SampleTimingMatchesClock =
    TEXT("Sleep gap and running-since time are in the samples' clock: about one sampling interval's sleep, runs start "
         "before their samples");
static constexpr const TCHAR* SamplerSettingsTraced =
    TEXT("Sampler settings are traced from the first sample on, matching the requested interval");
static constexpr const TCHAR* JitteredIntervalsSpread =
    TEXT("Jittered intervals stay within the jitter and spread across it");
static constexpr const TCHAR* DeadlinesDriftFree =
    TEXT("Sample deadlines keep to the schedule when on time and restart one interval after an overrun");
static constexpr const TCHAR* RequestSpacingFollowsInterval =
    TEXT("With precise timing, requests average one interval apart and spread across the jitter");
static constexpr const TCHAR* DeclarationsCarryLocation =
    TEXT("Declarations of the test's functions carry a relative file path and a definition line");
static constexpr const TCHAR* SameNamedMethodsHaveOwnIds =
    TEXT("Same-named methods of two classes in one file have an id each, declared at their own lines");
static constexpr const TCHAR* SpawnClosureHasOwnId =
    TEXT("A spawn closure has an id of its own, with the name of the function that spawned it and the spawn's line");
static constexpr const TCHAR* ResumedSpawnClosureHasOwnId =
    TEXT("A spawn closure resumed by another task keeps its own id");
static constexpr const TCHAR* SelfResumedSpawnClosureHasOwnId =
    TEXT("A spawn closure resumed by the function that spawned it, further down the stack, keeps its own id");
static constexpr const TCHAR* WhenClosureHasOwnId =
    TEXT("A when body has an id of its own, with its function's name and the when's line");
static constexpr const TCHAR* LiveSetClosureHasOwnId =
    TEXT("A set live's right-hand side has an id of its own, with its function's name and the set's line");
static constexpr const TCHAR* CompilerGeneratedFramesAreHidden =
    TEXT("Compiler-generated procedures are left out of callstacks, but InitSuper is kept");
static constexpr const TCHAR* NoNativeNextToSameName =
    TEXT("No native is next to a frame of the same name, as its parameter wrapper would be");
static constexpr const TCHAR* NativeWithNamedParamsUnderCaller =
    TEXT("A native with named parameters is right above its Verse caller, without its parameter wrapper");
static constexpr const TCHAR* NativesHaveNoFile = TEXT("Natives on the test's stacks are declared without a file");
} // namespace TestNames

// ===== Test Groups =====

// Structural integrity tests that always run regardless of filter.
// These validate that the trace is well-formed before checking content.
static const TSet<FString>& GetStructuralTests()
{
    static const TSet<FString> Tests = {
        TestNames::SamplesWereCollected,
        TestNames::StringDeclarationsExist,
        TestNames::StringIdsAreUnique,
        TestNames::DeclaredKeysAreUnique,
        TestNames::RedeclaredIdsKeepKey,
        TestNames::AllCallstackIdsReferenceDeclared,
        TestNames::AllSamplesHaveNonEmptyCallstacks,
        TestNames::NativeSamplesExist,
        TestNames::TracedFilePathsAreSanitized,
        TestNames::DeclaredFilesHaveLines,
    };
    return Tests;
}

// Named groups for -test-profiler-filter=<Group>.
// Each group is the set of domain-specific tests for a given test file.
static const TMap<FString, TSet<FString>>& GetTestGroups()
{
    static const TMap<FString, TSet<FString>> Groups = [] {
        TMap<FString, TSet<FString>> M;

        M.Add(TEXT("Sampling"),
              {
                  TestNames::NonNativeLoopIncludesOuter,
                  TestNames::NativeLoopIncludesOuter,
                  TestNames::NativeCallSampledAtReturn,
                  TestNames::LongNativeCallCovered,
                  TestNames::SampleTimingMatchesClock,
                  TestNames::DeclarationsCarryLocation,
                  TestNames::SameNamedMethodsHaveOwnIds,
                  TestNames::SpawnClosureHasOwnId,
                  TestNames::ResumedSpawnClosureHasOwnId,
                  TestNames::SelfResumedSpawnClosureHasOwnId,
                  TestNames::WhenClosureHasOwnId,
                  TestNames::LiveSetClosureHasOwnId,
                  TestNames::CompilerGeneratedFramesAreHidden,
                  TestNames::NoNativeNextToSameName,
                  TestNames::NativeWithNamedParamsUnderCaller,
                  TestNames::NativesHaveNoFile,
                  TestNames::SamplerSettingsTraced,
                  TestNames::JitteredIntervalsSpread,
                  TestNames::DeadlinesDriftFree,
                  TestNames::RequestSpacingFollowsInterval,
              });

        return M;
    }();
    return Groups;
}

// ===== Test Runner =====

bool FSamplingProfilerTestRunner::ShouldRun(const TCHAR* Name) const
{
    if (Filter.IsEmpty())
    {
        return true;
    }

    const FString NameStr(Name);

    bool bShouldRun = GetStructuralTests().Contains(NameStr);

    if (!bShouldRun)
    {
        bShouldRun = (NameStr == Filter);
    }

    if (!bShouldRun)
    {
        if (const TSet<FString>* Group = GetTestGroups().Find(Filter))
        {
            bShouldRun = Group->Contains(NameStr);
        }
    }

    return bShouldRun;
}

void FSamplingProfilerTestRunner::Test(const TCHAR* Name, TFunctionRef<bool(FString& OutDetail)> Func)
{
    if (!ShouldRun(Name))
    {
        ++Skipped;
        return;
    }

    FString Detail;
    if (Func(Detail))
    {
        UE_LOGF(LogSamplingProfilerTest,
                Display,
                "  PASS: %ls%ls%ls",
                Name,
                Detail.IsEmpty() ? TEXT("") : TEXT(" - "),
                *Detail);
        ++Passed;
    }
    else
    {
        UE_LOGF(LogSamplingProfilerTest,
                Error,
                "  FAIL: %ls%ls%ls",
                Name,
                Detail.IsEmpty() ? TEXT("") : TEXT(" - "),
                *Detail);
        ++Failed;
    }
}

void FSamplingProfilerTestRunner::Skip(const TCHAR* Name, const TCHAR* Reason)
{
    if (ShouldRun(Name))
    {
        UE_LOGF(LogSamplingProfilerTest, Display, "  SKIP: %ls - %ls", Name, Reason);
    }
    ++Skipped;
}

int32 FSamplingProfilerTestRunner::Summarize()
{
    // Log the summary at Error verbosity when any test failed so CI surfaces the
    // run as a failure.
    if (Failed > 0)
    {
        if (Skipped > 0)
        {
            UE_LOGF(
                LogSamplingProfilerTest, Error, "  Summary: %d passed, %d failed, %d skipped", Passed, Failed, Skipped);
        }
        else
        {
            UE_LOGF(LogSamplingProfilerTest, Error, "  Summary: %d passed, %d failed", Passed, Failed);
        }
    }
    else
    {
        if (Skipped > 0)
        {
            UE_LOGF(LogSamplingProfilerTest,
                    Display,
                    "  Summary: %d passed, %d failed, %d skipped",
                    Passed,
                    Failed,
                    Skipped);
        }
        else
        {
            UE_LOGF(LogSamplingProfilerTest, Display, "  Summary: %d passed, %d failed", Passed, Failed);
        }
    }
    return Failed;
}

// ===== Helpers =====

static bool CallstackContainsFunction(const TArray<uint32>& Callstack,
                                      const TMap<uint32, FString>& StringIdToName,
                                      const FString& Substring,
                                      bool bExactMatch = false)
{
    for (uint32 StringId : Callstack)
    {
        if (const FString* Name = StringIdToName.Find(StringId))
        {
            if (bExactMatch ? Name->Equals(Substring) : Name->Contains(Substring))
            {
                return true;
            }
        }
    }
    return false;
}

// ===== Verification =====

int32 FSamplingProfilerTestRunner::VerifySamplingProfilerTrace(const FString& TraceFilePath)
{
    UE_LOGF(LogSamplingProfilerTest, Display, "Sampling Profiler Test Results:");

    UE::Trace::FFileDataStream DataStream;
    {
        if (!DataStream.Open(*TraceFilePath))
        {
            UE_LOGF(LogSamplingProfilerTest, Error, "FAIL: Could not open trace file %ls!", *TraceFilePath);
            return 1;
        }
    }

    FSamplingProfilerTestAnalyzer Analyzer;
    UE::Trace::FAnalysisContext AnalysisContext;
    AnalysisContext.AddAnalyzer(Analyzer);
    AnalysisContext.Process(DataStream).Wait();

    FSamplingProfilerTestRunner Runner;
    FParse::Value(FCommandLine::Get(), TEXT("-test-profiler-filter="), Runner.Filter);

    using FDeclaredString = FSamplingProfilerTestAnalyzer::FDeclaredString;

    TMap<uint32, const FDeclaredString*> Declarations;
    for (const FDeclaredString& Declaration : Analyzer.DeclaredStrings)
    {
        Declarations.FindOrAdd(Declaration.Id, &Declaration);
    }

    // --- Structural tests ---

    Runner.Test(TestNames::SamplesWereCollected, [&](FString& Detail) {
        const int32 Total = Analyzer.BytecodeSamples.Num() + Analyzer.NativeSamples.Num();
        Detail = FString::Printf(
            TEXT("%d bytecode, %d native"), Analyzer.BytecodeSamples.Num(), Analyzer.NativeSamples.Num());
        return Total > 0;
    });

    Runner.Test(TestNames::StringDeclarationsExist, [&](FString& Detail) {
        Detail = FString::Printf(TEXT("%d strings"), Analyzer.DeclaredStrings.Num());
        return Analyzer.DeclaredStrings.Num() > 0;
    });

    // The harness's one trace connection is made before any Verse code runs, so no declaration is re-sent on connect.
    Runner.Test(TestNames::StringIdsAreUnique, [&Analyzer](FString& Detail) {
        TSet<uint32> SeenIds;
        for (const FDeclaredString& Declaration : Analyzer.DeclaredStrings)
        {
            if (SeenIds.Contains(Declaration.Id))
            {
                Detail = FString::Printf(TEXT("Duplicate Id=%u Name='%s'"), Declaration.Id, *Declaration.Name);
                return false;
            }
            SeenIds.Add(Declaration.Id);
        }
        return true;
    });

    // Sorted rather than hashed: FString hashing ignores case, and Verse names don't.
    Runner.Test(TestNames::DeclaredKeysAreUnique, [&Analyzer](FString& Detail) {
        auto CompareKeys = [](const FDeclaredString& A, const FDeclaredString& B) -> int32 {
            int32 Order = A.Name.Compare(B.Name, ESearchCase::CaseSensitive);
            if (Order == 0)
            {
                Order = A.FilePath.Compare(B.FilePath, ESearchCase::CaseSensitive);
            }
            if (Order == 0)
            {
                Order = A.Line < B.Line ? -1 : (A.Line > B.Line ? 1 : 0);
            }
            return Order;
        };
        TArray<FDeclaredString> Sorted = Analyzer.DeclaredStrings;
        Sorted.Sort(
            [&CompareKeys](const FDeclaredString& A, const FDeclaredString& B) { return CompareKeys(A, B) < 0; });
        for (int32 Index = 1; Index < Sorted.Num(); ++Index)
        {
            const FDeclaredString& Previous = Sorted[Index - 1];
            const FDeclaredString& Declaration = Sorted[Index];
            if (Previous.Id != Declaration.Id && CompareKeys(Previous, Declaration) == 0)
            {
                Detail = FString::Printf(TEXT("%s in '%s' at line %u is declared as Id=%u and Id=%u"),
                                         *Declaration.Name,
                                         *Declaration.FilePath,
                                         Declaration.Line,
                                         Previous.Id,
                                         Declaration.Id);
                return false;
            }
        }
        return true;
    });

    Runner.Test(TestNames::RedeclaredIdsKeepKey, [&Analyzer, &Declarations](FString& Detail) {
        for (const FDeclaredString& Declaration : Analyzer.DeclaredStrings)
        {
            const FDeclaredString* First = Declarations.FindChecked(Declaration.Id);
            if (!First->Name.Equals(Declaration.Name, ESearchCase::CaseSensitive)
                || !First->FilePath.Equals(Declaration.FilePath, ESearchCase::CaseSensitive)
                || First->Line != Declaration.Line)
            {
                Detail = FString::Printf(
                    TEXT("Id=%u is declared as '%s' in '%s' at line %u, then as '%s' in '%s' at line %u"),
                    Declaration.Id,
                    *First->Name,
                    *First->FilePath,
                    First->Line,
                    *Declaration.Name,
                    *Declaration.FilePath,
                    Declaration.Line);
                return false;
            }
        }
        return true;
    });

    Runner.Test(TestNames::AllCallstackIdsReferenceDeclared, [&](FString& Detail) {
        TSet<uint32> ValidIds;
        for (const auto& DS : Analyzer.DeclaredStrings)
        {
            ValidIds.Add(DS.Id);
        }

        for (int32 i = 0; i < Analyzer.BytecodeSamples.Num(); ++i)
        {
            for (uint32 StringId : Analyzer.BytecodeSamples[i].Callstack)
            {
                if (!ValidIds.Contains(StringId))
                {
                    Detail = FString::Printf(TEXT("BytecodeSample[%d] references undeclared Id=%u"), i, StringId);
                    return false;
                }
            }
        }
        for (int32 i = 0; i < Analyzer.NativeSamples.Num(); ++i)
        {
            for (uint32 StringId : Analyzer.NativeSamples[i].Callstack)
            {
                if (!ValidIds.Contains(StringId))
                {
                    Detail = FString::Printf(TEXT("NativeSample[%d] references undeclared Id=%u"), i, StringId);
                    return false;
                }
            }
        }
        return true;
    });

    Runner.Test(TestNames::AllSamplesHaveNonEmptyCallstacks, [&](FString& Detail) {
        int32 Empty = 0;
        for (const auto& S : Analyzer.BytecodeSamples)
        {
            if (S.Callstack.Num() == 0)
                ++Empty;
        }
        for (const auto& S : Analyzer.NativeSamples)
        {
            if (S.Callstack.Num() == 0)
                ++Empty;
        }
        if (Empty > 0)
        {
            Detail = FString::Printf(TEXT("%d samples had empty callstacks"), Empty);
        }
        return Empty == 0;
    });

    Runner.Test(TestNames::NativeSamplesExist, [&](FString& Detail) {
        Detail = FString::Printf(TEXT("%d native samples"), Analyzer.NativeSamples.Num());
        return Analyzer.NativeSamples.Num() > 0;
    });

    Runner.Test(TestNames::TracedFilePathsAreSanitized, [](FString& Detail) {
        const TPair<const TCHAR*, const TCHAR*> Cases[] = {
            {TEXT("Sub/foo.verse"), TEXT("Sub/foo.verse")},
            {TEXT("Sub\\foo.verse"), TEXT("Sub/foo.verse")},
            {TEXT("foo.verse"), TEXT("foo.verse")},
            {TEXT("D:/a/b/foo.verse"), TEXT("foo.verse")},
            {TEXT("D:\\a\\foo.verse"), TEXT("foo.verse")},
            {TEXT("/home/a/foo.verse"), TEXT("foo.verse")},
            {TEXT("\\\\server\\a\\foo.verse"), TEXT("foo.verse")},
            {TEXT("../../Users/a/foo.verse"), TEXT("foo.verse")},
            {TEXT("Sub/../../foo.verse"), TEXT("foo.verse")},
            {TEXT(""), TEXT("")},
        };
        for (const TPair<const TCHAR*, const TCHAR*>& Case : Cases)
        {
            const FString Traced = Verse::FSamplingProfiler::GetTracedFilePath(Case.Key);
            if (!Traced.Equals(Case.Value, ESearchCase::CaseSensitive))
            {
                Detail = FString::Printf(TEXT("'%s' is traced as '%s', expected '%s'"), Case.Key, *Traced, Case.Value);
                return false;
            }
        }
        return true;
    });

    Runner.Test(TestNames::DeclaredFilesHaveLines, [&Analyzer](FString& Detail) {
        for (const FSamplingProfilerTestAnalyzer::FDeclaredString& Declaration : Analyzer.DeclaredStrings)
        {
            if (Declaration.FilePath.IsEmpty() != (Declaration.Line == 0))
            {
                Detail = FString::Printf(
                    TEXT("%s is declared in '%s' at line %u"), *Declaration.Name, *Declaration.FilePath, Declaration.Line);
                return false;
            }
        }
        return true;
    });

    // --- Sampling tests ---
    // For each test: every sample containing the inner function must also contain
    // the outer frame. This validates that the profiler correctly walks the
    // callstack through sync: and spawn: boundaries.

    auto CheckInnerIncludesOuter = [&](FString& Detail, const FString& InnerFunc, const FString& OuterFunc) -> bool {
        int32 InnerSamples = 0;

        auto CheckCallstack = [&](const TArray<uint32>& Callstack) -> bool {
            if (!CallstackContainsFunction(Callstack, Analyzer.StringIdToName, InnerFunc))
            {
                return true;
            }
            ++InnerSamples;
            if (!CallstackContainsFunction(Callstack, Analyzer.StringIdToName, OuterFunc))
            {
                FString CallstackStr;
                for (uint32 StringId : Callstack)
                {
                    const FString* Name = Analyzer.StringIdToName.Find(StringId);
                    CallstackStr += (Name ? *Name : TEXT("?")) + TEXT(" -> ");
                }
                Detail = FString::Printf(TEXT("Missing %s: %s"), *OuterFunc, *CallstackStr);
                return false;
            }
            return true;
        };

        for (const auto& S : Analyzer.BytecodeSamples)
        {
            if (!CheckCallstack(S.Callstack))
            {
                return false;
            }
        }
        for (const auto& S : Analyzer.NativeSamples)
        {
            if (!CheckCallstack(S.Callstack))
            {
                return false;
            }
        }

        if (InnerSamples == 0)
        {
            Detail = FString::Printf(TEXT("No samples containing %s"), *InnerFunc);
            return false;
        }
        Detail = FString::Printf(TEXT("%d samples verified"), InnerSamples);
        return true;
    };

    Runner.Test(TestNames::NonNativeLoopIncludesOuter, [&](FString& Detail) {
        return CheckInnerIncludesOuter(Detail, TEXT("SamplerVerseLoop"), TEXT("SamplerVerseSyncRunner"));
    });

    Runner.Test(TestNames::NativeLoopIncludesOuter, [&](FString& Detail) {
        return CheckInnerIncludesOuter(Detail, TEXT("SamplerNativeLoop"), TEXT("SamplerNativeSpawnRunner"));
    });

    using FNativeSample = FSamplingProfilerTestAnalyzer::FNativeSample;

    // The caller does little besides native spins, so nearly every sample in it should be answered when a spin returns,
    // name the native function innermost and carry the call's line. Accepted when Check also holds for the sample.
    auto CheckSpinSamples = [&Analyzer](FString& Detail,
                                        const FString& CallerFunc,
                                        TFunctionRef<bool(const FNativeSample&)> Check) -> bool {
        int32 CallerSamples = 0;
        int32 AcceptedSamples = 0;
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            if (CallstackContainsFunction(S.Callstack, Analyzer.StringIdToName, CallerFunc))
            {
                ++CallerSamples;
            }
        }
        for (const FSamplingProfilerTestAnalyzer::FNativeSample& S : Analyzer.NativeSamples)
        {
            if (!CallstackContainsFunction(S.Callstack, Analyzer.StringIdToName, CallerFunc))
            {
                continue;
            }
            ++CallerSamples;
            const FString* Innermost = S.Callstack.Num() > 0 ? Analyzer.StringIdToName.Find(S.Callstack[0]) : nullptr;
            if (Innermost && Innermost->Contains(TEXT("SpinMicroseconds")) && S.Line > 0 && S.SleepGap > 0 && Check(S))
            {
                ++AcceptedSamples;
            }
        }
        Detail = FString::Printf(TEXT("%d of %d samples"), AcceptedSamples, CallerSamples);
        return CallerSamples > 0 && AcceptedSamples * 10 >= CallerSamples * 8;
    };

    // The trace was written by this process, so its cycles are FPlatformTime's.
    auto ToMicroseconds = [](uint64 Cycles) { return FPlatformTime::ToSeconds64(Cycles) * 1.0e6; };

    // Each assert enters the VM from the top level, so the run started within the assert's 200 ms of spins: a
    // RunningSince converted too early fails the second bound.
    Runner.Test(TestNames::NativeCallSampledAtReturn, [&CheckSpinSamples, &ToMicroseconds](FString& Detail) {
        return CheckSpinSamples(Detail, TEXT("SamplerNativeStall"), [&ToMicroseconds](const FNativeSample& S) {
            return S.RunningSince <= S.PreviousCycles && ToMicroseconds(S.Cycles - S.RunningSince) <= 1'000'000.0;
        });
    });

    // Starts each sample where FVerseAnalyzer::ComputeSampleGap does, which for a 20 ms spin should cover nearly the
    // whole call.
    Runner.Test(TestNames::LongNativeCallCovered, [&CheckSpinSamples, &ToMicroseconds](FString& Detail) {
        return CheckSpinSamples(Detail, TEXT("SamplerLongNativeCall"), [&ToMicroseconds](const FNativeSample& S) {
            const uint64 OneSleepEarlierCycles = S.Cycles - FMath::Min<uint64>(S.SleepGap, S.Cycles);
            const uint64 StartCycles =
                FMath::Clamp(FMath::Min(S.RunningSince, OneSleepEarlierCycles), S.PreviousCycles, S.Cycles);
            return ToMicroseconds(S.Cycles - StartCycles) >= 18'000.0;
        });
    });

    // The analyzer reads SleepGap as a duration in the samples' clock, so a unit change in the runtime fails the sleep
    // bounds.
    Runner.Test(TestNames::SampleTimingMatchesClock, [&Analyzer, &ToMicroseconds](FString& Detail) {
        TArray<double> SleepMicroseconds;
        int32 BadRunningSince = 0;
        auto CheckSample = [&SleepMicroseconds, &BadRunningSince, &ToMicroseconds](uint64 Cycles, uint64 RunningSince,
                                                                                   uint32 SleepGap) {
            if (RunningSince == 0 || RunningSince > Cycles)
            {
                ++BadRunningSince;
            }
            if (SleepGap > 0)
            {
                SleepMicroseconds.Add(ToMicroseconds(SleepGap));
            }
        };
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            CheckSample(S.Cycles, S.RunningSince, S.SleepGap);
        }
        for (const FNativeSample& S : Analyzer.NativeSamples)
        {
            CheckSample(S.Cycles, S.RunningSince, S.SleepGap);
        }
        if (SleepMicroseconds.Num() == 0)
        {
            Detail = TEXT("No requested samples");
            return false;
        }
        SleepMicroseconds.Sort();
        const double MedianSleepMicroseconds = SleepMicroseconds[SleepMicroseconds.Num() / 2];

        // A sleep gap is the interval less the previous pass, so wide bounds still catch a unit mistake. With precise
        // timing a gap can't exceed about one jittered interval, which also catches an interval that was ignored.
        const bool bHasSettings = Analyzer.SamplerSettings.Num() > 0;
        const double IntervalMicroseconds = bHasSettings ? double(Analyzer.SamplerSettings[0].IntervalMicroseconds) : 1000.0;
        const bool bPreciseTiming = bHasSettings && Analyzer.SamplerSettings[0].bPreciseTiming;
        const double MaxMedianMicroseconds =
            bPreciseTiming ? 1.5 * IntervalMicroseconds : 20.0 * IntervalMicroseconds + 10'000.0;
        Detail = FString::Printf(
            TEXT("Median sleep %.0f us over %d samples at a %.0f us interval%s, %d samples with a bad running-since time"),
            MedianSleepMicroseconds,
            SleepMicroseconds.Num(),
            IntervalMicroseconds,
            bPreciseTiming ? TEXT(" with precise timing") : TEXT(""),
            BadRunningSince);
        return BadRunningSince == 0 && MedianSleepMicroseconds >= IntervalMicroseconds / 4.0 &&
               MedianSleepMicroseconds <= MaxMedianMicroseconds;
    });

    Runner.Test(TestNames::SamplerSettingsTraced, [&Analyzer](FString& Detail) {
        if (Analyzer.SamplerSettings.Num() == 0)
        {
            Detail = TEXT("No sampler settings traced");
            return false;
        }

        uint64 FirstSampleCycles = MAX_uint64;
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            FirstSampleCycles = FMath::Min(FirstSampleCycles, S.Cycles);
        }
        for (const FNativeSample& S : Analyzer.NativeSamples)
        {
            FirstSampleCycles = FMath::Min(FirstSampleCycles, S.Cycles);
        }

        const FSamplingProfilerTestAnalyzer::FSamplerSettings& First = Analyzer.SamplerSettings[0];
        const Verse::FSamplingProfilerSettings Requested = Verse::GetEffectiveSamplingProfilerSettings();
        Detail = FString::Printf(TEXT("%d settings events; first: %u us, %u%% jitter, precise %d; requested %u us, precise %d"),
                                 Analyzer.SamplerSettings.Num(),
                                 First.IntervalMicroseconds,
                                 uint32(First.JitterPercent),
                                 int32(First.bPreciseTiming),
                                 Requested.IntervalMicroseconds,
                                 int32(Requested.bPreciseTiming));
        return First.Cycles <= FirstSampleCycles && First.IntervalMicroseconds == Requested.IntervalMicroseconds &&
               First.bPreciseTiming == Requested.bPreciseTiming && First.JitterPercent == 10;
    });

    Runner.Test(TestNames::JitteredIntervalsSpread, [](FString& Detail) {
        FRandomStream Stream(1234);
        constexpr int32 NumIntervals = 10'000;
        uint32 MinInterval = MAX_uint32;
        uint32 MaxInterval = 0;
        double SumIntervals = 0.0;
        for (int32 Index = 0; Index < NumIntervals; ++Index)
        {
            const uint32 Interval = Verse::SelectJitteredSamplingIntervalMicroseconds(1000, 10, Stream);
            MinInterval = FMath::Min(MinInterval, Interval);
            MaxInterval = FMath::Max(MaxInterval, Interval);
            SumIntervals += double(Interval);
        }
        const double MeanInterval = SumIntervals / double(NumIntervals);

        uint32 MinShortInterval = MAX_uint32;
        uint32 MaxShortInterval = 0;
        for (int32 Index = 0; Index < NumIntervals; ++Index)
        {
            const uint32 Interval = Verse::SelectJitteredSamplingIntervalMicroseconds(100, 10, Stream);
            MinShortInterval = FMath::Min(MinShortInterval, Interval);
            MaxShortInterval = FMath::Max(MaxShortInterval, Interval);
        }

        const bool bNoJitterIsExact = Verse::SelectJitteredSamplingIntervalMicroseconds(1000, 0, Stream) == 1000;
        Detail = FString::Printf(TEXT("1000 us: %u..%u, mean %.1f; 100 us: %u..%u; no jitter exact %d"),
                                 MinInterval, MaxInterval, MeanInterval, MinShortInterval, MaxShortInterval,
                                 int32(bNoJitterIsExact));
        return MinInterval >= 900 && MaxInterval <= 1100 && MinInterval <= 920 && MaxInterval >= 1080 &&
               FMath::Abs(MeanInterval - 1000.0) <= 5.0 && MinShortInterval >= 90 && MaxShortInterval <= 110 &&
               bNoJitterIsExact;
    });

    Runner.Test(TestNames::DeadlinesDriftFree, [](FString& Detail) {
        constexpr uint64 Interval = 100;

        // On time, each deadline is exactly one interval after the last, however late within it the pass ended.
        uint64 Deadline = 1000;
        bool bOnTimeDriftFree = true;
        for (uint64 Step = 1; Step <= 50; ++Step)
        {
            Deadline = Verse::ComputeNextSampleDeadline(Deadline, Deadline + Interval - 1, Interval);
            bOnTimeDriftFree &= Deadline == 1000 + Step * Interval;
        }

        const bool bOverrunRestarts = Verse::ComputeNextSampleDeadline(1000, 5000, Interval) == 5100;
        const bool bAtDeadlineRestarts = Verse::ComputeNextSampleDeadline(1000, 1100, Interval) == 1200;
        const bool bResumeStartsOneIntervalLater = Verse::ComputeNextSampleDeadline(7000, 7000, Interval) == 7100;
        Detail = FString::Printf(TEXT("on time %d, overrun %d, at deadline %d, resume %d"),
                                 int32(bOnTimeDriftFree), int32(bOverrunRestarts), int32(bAtDeadlineRestarts),
                                 int32(bResumeStartsOneIntervalLater));
        return bOnTimeDriftFree && bOverrunRestarts && bAtDeadlineRestarts && bResumeStartsOneIntervalLater;
    });

    // Checks the loop end to end, where the two tests above only check its helpers: deadlines that drifted by the pass
    // time would raise the mean, and a missing jitter would leave the spacing flat.
    if (Analyzer.SamplerSettings.Num() == 0 || !Analyzer.SamplerSettings[0].bPreciseTiming)
    {
        // A sleep-only wait wakes late by a varying amount, so only a precise run holds the schedule checked here.
        Runner.Skip(TestNames::RequestSpacingFollowsInterval, TEXT("needs a run with --sample-precise"));
    }
    else
    {
        Runner.Test(TestNames::RequestSpacingFollowsInterval, [&Analyzer, &ToMicroseconds](FString& Detail) {
            const double IntervalMicroseconds = double(Analyzer.SamplerSettings[0].IntervalMicroseconds);
            const double JitterPercent = double(Analyzer.SamplerSettings[0].JitterPercent);

            TArray<uint64> RequestedCycles;
            for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
            {
                if (S.SleepGap > 0)
                {
                    RequestedCycles.Add(S.Cycles);
                }
            }
            for (const FNativeSample& S : Analyzer.NativeSamples)
            {
                if (S.SleepGap > 0)
                {
                    RequestedCycles.Add(S.Cycles);
                }
            }
            RequestedCycles.Sort();

            // Gaps across an overrun (a long native call) or an idle VM aren't on the schedule.
            TArray<double> GapsMicroseconds;
            for (int32 Index = 1; Index < RequestedCycles.Num(); ++Index)
            {
                const double GapMicroseconds = ToMicroseconds(RequestedCycles[Index] - RequestedCycles[Index - 1]);
                if (GapMicroseconds > 0.5 * IntervalMicroseconds && GapMicroseconds < 1.5 * IntervalMicroseconds)
                {
                    GapsMicroseconds.Add(GapMicroseconds);
                }
            }
            if (GapsMicroseconds.Num() < 50)
            {
                Detail = FString::Printf(TEXT("Only %d gaps on schedule"), GapsMicroseconds.Num());
                return false;
            }

            double SumMicroseconds = 0.0;
            for (const double Gap : GapsMicroseconds)
            {
                SumMicroseconds += Gap;
            }
            const double MeanMicroseconds = SumMicroseconds / double(GapsMicroseconds.Num());
            GapsMicroseconds.Sort();
            const double SpreadMicroseconds = GapsMicroseconds[GapsMicroseconds.Num() * 95 / 100] - GapsMicroseconds[GapsMicroseconds.Num() * 5 / 100];

            // Uniform jitter of +/-J% puts the 5th to 95th percentile 1.8 * J% of the interval apart.
            const double MinSpreadMicroseconds = 0.6 * JitterPercent / 100.0 * IntervalMicroseconds;
            Detail = FString::Printf(TEXT("%d gaps, mean %.1f us, p5..p95 spread %.1f us at a %.0f us interval with %.0f%% jitter"),
                                     GapsMicroseconds.Num(), MeanMicroseconds, SpreadMicroseconds, IntervalMicroseconds, JitterPercent);
            return FMath::Abs(MeanMicroseconds - IntervalMicroseconds) <= 0.05 * IntervalMicroseconds &&
                   SpreadMicroseconds >= MinSpreadMicroseconds;
        });
    }

    Runner.Test(TestNames::DeclarationsCarryLocation, [&Analyzer](FString& Detail) {
        int32 Checked = 0;
        for (const FDeclaredString& Declaration : Analyzer.DeclaredStrings)
        {
            if (!Declaration.Name.Contains(TEXT("Sampler"), ESearchCase::CaseSensitive))
            {
                continue;
            }
            ++Checked;
            if (!Declaration.FilePath.EndsWith(TEXT(".versetest")) || !FPathViews::IsRelativePath(Declaration.FilePath)
                || Declaration.Line == 0)
            {
                Detail = FString::Printf(
                    TEXT("%s is declared in '%s' at line %u"), *Declaration.Name, *Declaration.FilePath, Declaration.Line);
                return false;
            }
        }
        Detail = FString::Printf(TEXT("%d declarations"), Checked);
        return Checked > 0;
    });

    auto FindSampledDeclarations = [&Analyzer, &Declarations](const TCHAR* Function,
                                                              TSet<uint32>& OutIds,
                                                              TSet<uint32>& OutLines) {
        auto AddCallstack = [&Analyzer, Function, &OutIds](const TArray<uint32>& Callstack) {
            for (uint32 StringId : Callstack)
            {
                const FString* Name = Analyzer.StringIdToName.Find(StringId);
                if (Name && Name->Contains(Function, ESearchCase::CaseSensitive))
                {
                    OutIds.Add(StringId);
                }
            }
        };
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            AddCallstack(S.Callstack);
        }
        for (const FSamplingProfilerTestAnalyzer::FNativeSample& S : Analyzer.NativeSamples)
        {
            AddCallstack(S.Callstack);
        }
        for (uint32 Id : OutIds)
        {
            OutLines.Add(Declarations.FindChecked(Id)->Line);
        }
    };
    auto DescribeDeclarations = [](const TSet<uint32>& Ids, const TSet<uint32>& Lines) {
        return FString::Printf(TEXT("%d ids, lines %s"),
                               Ids.Num(),
                               *FString::JoinBy(Lines, TEXT(", "), [](uint32 Line) { return LexToString(Line); }));
    };

    auto AllCallstacksSatisfy = [&Analyzer](TFunctionRef<bool(const TArray<uint32>&)> Predicate) {
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            if (!Predicate(S.Callstack))
            {
                return false;
            }
        }
        for (const FSamplingProfilerTestAnalyzer::FNativeSample& S : Analyzer.NativeSamples)
        {
            if (!Predicate(S.Callstack))
            {
                return false;
            }
        }
        return true;
    };

    // On the test's stacks, those with a Sampler frame, every frame whose name contains Callee is right above a frame
    // whose name contains Caller, declared at CallerLine. Other test files call some of the same natives.
    auto CheckDirectCaller = [&Analyzer, &Declarations, &AllCallstacksSatisfy](FString& Detail,
                                                                               const TCHAR* Callee,
                                                                               const TCHAR* Caller,
                                                                               uint32 CallerLine) -> bool {
        int32 Calls = 0;
        const bool bAllDirect = AllCallstacksSatisfy(
            [&Analyzer, &Declarations, &Detail, &Calls, Callee, Caller, CallerLine](const TArray<uint32>& Callstack) {
                if (!CallstackContainsFunction(Callstack, Analyzer.StringIdToName, TEXT("Sampler")))
                {
                    return true;
                }
                for (int32 Index = 0; Index < Callstack.Num(); ++Index)
                {
                    const FDeclaredString* Frame = Declarations.FindRef(Callstack[Index]);
                    if (!Frame || !Frame->Name.Contains(Callee, ESearchCase::CaseSensitive))
                    {
                        continue;
                    }
                    ++Calls;
                    const FDeclaredString* Next =
                        Callstack.IsValidIndex(Index + 1) ? Declarations.FindRef(Callstack[Index + 1]) : nullptr;
                    if (!Next || !Next->Name.Contains(Caller, ESearchCase::CaseSensitive) || Next->Line != CallerLine)
                    {
                        Detail = FString::Printf(TEXT("%s is right above '%s' at line %u"),
                                                 *Frame->Name,
                                                 Next ? *Next->Name : TEXT(""),
                                                 Next ? Next->Line : 0u);
                        return false;
                    }
                }
                return true;
            });
        if (bAllDirect)
        {
            Detail = FString::Printf(TEXT("%d frames of %s"), Calls, Callee);
        }
        return bAllDirect && Calls > 0;
    };

    // Function and its closure have an id each, both of Function's name, declared at FunctionLine and ClosureLine, and
    // every frame of Work, which the closure calls, is right above the closure.
    auto CheckClosure = [&Analyzer, &FindSampledDeclarations, &DescribeDeclarations, &CheckDirectCaller](
                            FString& Detail,
                            const TCHAR* Work,
                            const TCHAR* Function,
                            uint32 FunctionLine,
                            uint32 ClosureLine) -> bool {
        TSet<uint32> Ids;
        TSet<uint32> Lines;
        FindSampledDeclarations(Function, Ids, Lines);
        const FString* FunctionName = nullptr;
        bool bOneName = true;
        for (uint32 Id : Ids)
        {
            const FString& Name = Analyzer.StringIdToName.FindChecked(Id);
            bOneName = bOneName && (!FunctionName || FunctionName->Equals(Name, ESearchCase::CaseSensitive));
            FunctionName = &Name;
        }
        FString CallerDetail;
        const bool bWorkUnderClosure = CheckDirectCaller(CallerDetail, Work, Function, ClosureLine);
        Detail = FString::Printf(TEXT("%s%s; %s"),
                                 *DescribeDeclarations(Ids, Lines),
                                 bOneName ? TEXT("") : TEXT(" of different names"),
                                 *CallerDetail);
        return bOneName && bWorkUnderClosure && Ids.Num() == 2 && Lines.Num() == 2 && Lines.Contains(FunctionLine)
            && Lines.Contains(ClosureLine);
    };

    // The two SamplerSameName methods of SamplingProfiler.versetest are at lines 78 and 85.
    Runner.Test(TestNames::SameNamedMethodsHaveOwnIds,
                [&FindSampledDeclarations, &DescribeDeclarations](FString& Detail) {
                    TSet<uint32> Ids;
                    TSet<uint32> Lines;
                    FindSampledDeclarations(TEXT("SamplerSameName"), Ids, Lines);
                    Detail = DescribeDeclarations(Ids, Lines);
                    return Ids.Num() == 2 && Lines.Num() == 2 && Lines.Contains(78) && Lines.Contains(85);
                });

    // SamplerNativeSpawnRunner is at line 42 of SamplingProfiler.versetest, its spawn at line 43.
    Runner.Test(TestNames::SpawnClosureHasOwnId, [&CheckClosure](FString& Detail) {
        return CheckClosure(Detail, TEXT("SamplerNativeLoop"), TEXT("SamplerNativeSpawnRunner"), 42, 43);
    });

    // SamplerSuspendingSpawner is at line 120 of SamplingProfiler.versetest, its spawn at line 121.
    Runner.Test(TestNames::ResumedSpawnClosureHasOwnId, [&CheckClosure](FString& Detail) {
        return CheckClosure(Detail, TEXT("SamplerAwaitThenWork"), TEXT("SamplerSuspendingSpawner"), 120, 121);
    });

    // SamplerSelfResumingSpawner is at line 145 of SamplingProfiler.versetest, its spawn at line 147.
    Runner.Test(TestNames::SelfResumedSpawnClosureHasOwnId, [&CheckClosure](FString& Detail) {
        return CheckClosure(
            Detail, TEXT("SamplerAwaitThenSelfResumedWork"), TEXT("SamplerSelfResumingSpawner"), 145, 147);
    });

    // SamplerWhenRunner is at line 165 of SamplingProfiler.versetest, its when at line 166.
    Runner.Test(TestNames::WhenClosureHasOwnId, [&CheckClosure](FString& Detail) {
        return CheckClosure(Detail, TEXT("SamplerWhenWork"), TEXT("SamplerWhenRunner"), 165, 166);
    });

    // SamplerLiveRunner is at line 182 of SamplingProfiler.versetest, its set live at line 185. The right-hand side's
    // function and the loop that calls it again when Input changes are both at that line, so they share an id.
    Runner.Test(TestNames::LiveSetClosureHasOwnId, [&CheckClosure](FString& Detail) {
        return CheckClosure(Detail, TEXT("SamplerLiveWork"), TEXT("SamplerLiveRunner"), 182, 185);
    });

    // A compiler-generated frame stays only when the whole stack is compiler-generated, as its innermost frame. Native
    // parameter wrappers have their natives' names, so the tests below check them. InitSuper evaluates the delegating
    // call's arguments, so it stays, declared at that call: line 215 of SamplingProfiler.versetest.
    Runner.Test(TestNames::CompilerGeneratedFramesAreHidden,
                [&Analyzer, &AllCallstacksSatisfy, &CheckDirectCaller](FString& Detail) {
                    const bool bHidden = AllCallstacksSatisfy([&Analyzer, &Detail](const TArray<uint32>& Callstack) {
                        if (Callstack.Num() == 1)
                        {
                            return true;
                        }
                        for (uint32 StringId : Callstack)
                        {
                            const FString* Name = Analyzer.StringIdToName.Find(StringId);
                            if (Name
                                && (Name->Equals(TEXT("__SpawnedFunction__"), ESearchCase::CaseSensitive)
                                    || Name->Equals(TEXT("__SpawnReturnImpl__"), ESearchCase::CaseSensitive)
                                    || Name->EndsWith(TEXT("_BodyWrapper"), ESearchCase::CaseSensitive)))
                            {
                                Detail = FString::Printf(
                                    TEXT("%s is on a stack of %d frames"), **Name, Callstack.Num());
                                return false;
                            }
                        }
                        return true;
                    });
                    return bHidden && CheckDirectCaller(Detail, TEXT("SamplerMakeBase"), TEXT("InitSuper"), 215);
                });

    // A leaked parameter wrapper would sit right under its native, with the same name. A closure sits right above its
    // function, with the same name, but both have a file.
    Runner.Test(TestNames::NoNativeNextToSameName, [&Analyzer, &Declarations, &AllCallstacksSatisfy](FString& Detail) {
        return AllCallstacksSatisfy([&Analyzer, &Declarations, &Detail](const TArray<uint32>& Callstack) {
            if (!CallstackContainsFunction(Callstack, Analyzer.StringIdToName, TEXT("Sampler")))
            {
                return true;
            }
            for (int32 Index = 1; Index < Callstack.Num(); ++Index)
            {
                const FDeclaredString* Inner = Declarations.FindRef(Callstack[Index - 1]);
                const FDeclaredString* Outer = Declarations.FindRef(Callstack[Index]);
                if (Inner && Outer && Inner->Name.Equals(Outer->Name, ESearchCase::CaseSensitive)
                    && (Inner->FilePath.IsEmpty() || Outer->FilePath.IsEmpty()))
                {
                    Detail = FString::Printf(TEXT("%s is next to a frame of the same name"), *Inner->Name);
                    return false;
                }
            }
            return true;
        });
    });

    // SamplerNamedParamsCaller is at line 232 of SamplingProfiler.versetest.
    Runner.Test(TestNames::NativeWithNamedParamsUnderCaller, [&CheckDirectCaller](FString& Detail) {
        return CheckDirectCaller(Detail, TEXT("ReportedNativeNamed"), TEXT("SamplerNamedParamsCaller"), 232);
    });

    // A leaked parameter wrapper would be declared under its native's name, with a file.
    Runner.Test(TestNames::NativesHaveNoFile, [&Analyzer](FString& Detail) {
        TSet<uint32> Ids;
        auto AddCallstack = [&Analyzer, &Ids](const TArray<uint32>& Callstack) {
            if (CallstackContainsFunction(Callstack, Analyzer.StringIdToName, TEXT("Sampler")))
            {
                Ids.Append(Callstack);
            }
        };
        for (const FSamplingProfilerTestAnalyzer::FBytecodeSample& S : Analyzer.BytecodeSamples)
        {
            AddCallstack(S.Callstack);
        }
        for (const FSamplingProfilerTestAnalyzer::FNativeSample& S : Analyzer.NativeSamples)
        {
            AddCallstack(S.Callstack);
        }
        TSet<FString> NamesWithFile;
        TSet<FString> NamesWithoutFile;
        for (const FDeclaredString& Declaration : Analyzer.DeclaredStrings)
        {
            if (Ids.Contains(Declaration.Id))
            {
                (Declaration.FilePath.IsEmpty() ? NamesWithoutFile : NamesWithFile).Add(Declaration.Name);
            }
        }
        for (const FString& Name : NamesWithoutFile)
        {
            if (NamesWithFile.Contains(Name))
            {
                Detail = FString::Printf(TEXT("%s is declared both with and without a file"), *Name);
                return false;
            }
        }
        Detail = FString::Printf(TEXT("%d names without a file"), NamesWithoutFile.Num());
        return !NamesWithoutFile.IsEmpty();
    });

    return Runner.Summarize();
}

#endif