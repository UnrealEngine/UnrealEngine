// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM

#include "TestSamplingProfiler.h"

#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"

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
    };

    struct FBytecodeSample
    {
        uint64 Cycles;
        uint32 BytecodeOffset;
        uint32 Line;
        TArray<uint32> Callstack;
    };

    struct FNativeSample
    {
        uint64 Cycles;
        TArray<uint32> Callstack;
    };

    TArray<FDeclaredString> DeclaredStrings;
    TArray<FBytecodeSample> BytecodeSamples;
    TArray<FNativeSample> NativeSamples;
    TMap<uint32, FString> StringIdToName;

    // IAnalyzer interface
    void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
    bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
    enum : uint16
    {
        RouteId_DeclareString,
        RouteId_BytecodeSample,
        RouteId_NativeSample,
    };
};

void FSamplingProfilerTestAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
    auto& Builder = Context.InterfaceBuilder;
    Builder.RouteEvent(RouteId_DeclareString, "Verse", "DeclareString");
    Builder.RouteEvent(RouteId_BytecodeSample, "Verse", "BytecodeSample");
    Builder.RouteEvent(RouteId_NativeSample, "Verse", "NativeSample");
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
        DeclaredStrings.Add(Entry);
        StringIdToName.Add(Entry.Id, Entry.Name);
        break;
    }
    case RouteId_BytecodeSample: {
        FBytecodeSample Sample;
        Sample.Cycles = EventData.GetValue<uint64>("Cycles");
        Sample.BytecodeOffset = EventData.GetValue<uint32>("BytecodeOffset");
        Sample.Line = EventData.GetValue<uint32>("Line");
        TArrayView<const uint32> Callstack = EventData.GetArrayView<uint32>("Callstack");
        Sample.Callstack.Append(Callstack.GetData(), Callstack.Num());
        BytecodeSamples.Add(MoveTemp(Sample));
        break;
    }
    case RouteId_NativeSample: {
        FNativeSample Sample;
        Sample.Cycles = EventData.GetValue<uint64>("Cycles");
        TArrayView<const uint32> Callstack = EventData.GetArrayView<uint32>("Callstack");
        Sample.Callstack.Append(Callstack.GetData(), Callstack.Num());
        NativeSamples.Add(MoveTemp(Sample));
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
static constexpr const TCHAR* AllCallstackIdsReferenceDeclared = TEXT("All callstack IDs reference declared strings");
static constexpr const TCHAR* AllSamplesHaveNonEmptyCallstacks = TEXT("All samples have non-empty callstacks");
static constexpr const TCHAR* NativeSamplesExist = TEXT("Native samples exist");
// Sampling
static constexpr const TCHAR* NonNativeLoopIncludesOuter =
    TEXT("Non-native loop (sync): inner samples include outer frame");
static constexpr const TCHAR* NativeLoopIncludesOuter = TEXT("Native loop (spawn): inner samples include outer frame");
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
        TestNames::AllCallstackIdsReferenceDeclared,
        TestNames::AllSamplesHaveNonEmptyCallstacks,
        TestNames::NativeSamplesExist,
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
              });

        return M;
    }();
    return Groups;
}

// ===== Test Runner =====

void FSamplingProfilerTestRunner::Test(const TCHAR* Name, TFunctionRef<bool(FString& OutDetail)> Func)
{
    if (!Filter.IsEmpty())
    {
        const FString NameStr(Name);

        // Structural tests always run regardless of filter.
        bool bShouldRun = GetStructuralTests().Contains(NameStr);

        // Exact name match.
        if (!bShouldRun)
        {
            bShouldRun = (NameStr == Filter);
        }

        // Group keyword match.
        if (!bShouldRun)
        {
            if (const TSet<FString>* Group = GetTestGroups().Find(Filter))
            {
                bShouldRun = Group->Contains(NameStr);
            }
        }

        if (!bShouldRun)
        {
            ++Skipped;
            return;
        }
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

    Runner.Test(TestNames::StringIdsAreUnique, [&](FString& Detail) {
        TSet<uint32> SeenIds;
        for (const auto& DS : Analyzer.DeclaredStrings)
        {
            if (SeenIds.Contains(DS.Id))
            {
                Detail = FString::Printf(TEXT("Duplicate Id=%u Name='%s'"), DS.Id, *DS.Name);
                return false;
            }
            SeenIds.Add(DS.Id);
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

    return Runner.Summarize();
}

#endif