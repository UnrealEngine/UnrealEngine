// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseCompileBenchRunner.h"

#include "AutoRTFM.h"
#include "BenchmarkProject.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "CoreGlobals.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SolBuildDiagnostic.h"
#include "SolarisCVars.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/SourceProject/VerseVersion.h"

#include <stdio.h>

namespace
{
constexpr bool bGenerateAutoRTFMBytecode = UE_AUTORTFM;
constexpr int32 NumBuildPhases = static_cast<int32>(uLang::EBuildPhase::Num);
constexpr int32 MaxLoggedDiagnostics = 5;

enum EMetric : int32
{
	MetricTotal,
	MetricCreateSource,
	MetricIncrementalize,
	MetricBuildAll,
	MetricFirstPhase,
	NumMetrics = MetricFirstPhase + NumBuildPhases,
};

const TCHAR* const MetricNames[NumMetrics] = {
	TEXT("Total"),
	TEXT("CreateSource"),
	TEXT("Incrementalize"),
	TEXT("BuildAll"),
	TEXT("Parse"),
	TEXT("SemanticAnalysis"),
	TEXT("Localization"),
	TEXT("IrGeneration"),
	TEXT("CodeGen"),
	TEXT("Link"),
};

const TCHAR* const TraceNames[] = {
	TEXT("Verse.Parse"),
	TEXT("Verse.SemanticAnalysis"),
	TEXT("Verse.Localization"),
	TEXT("Verse.IrGeneration"),
	TEXT("Verse.CodeGen"),
	TEXT("Verse.Link"),
};
static_assert(UE_ARRAY_COUNT(TraceNames) == NumBuildPhases, "TraceNames must cover every uLang::EBuildPhase.");

// A scenario's acceptable rebuild set is a band: every package in the "required" set must recompile, and nothing
// outside the "allowed" set may. A body-only change currently recompiles the shared package's dependents (the
// dependent fingerprint chains through the dependency digest), so SharedToDependents accepts the whole band and the
// table's compiled count surfaces where the engine currently sits.
enum class EExpectedRebuild : uint8
{
	All,
	None,
	SharedToDependents,
	SharedAndDependents,
};

struct FStepDefinition
{
	const TCHAR* Name;
	FBenchEdit Edit;
	bool bColdBuild;
	EExpectedRebuild Expected;
};

struct FStepResult
{
	TArray<double> Samples[NumMetrics];
	TSet<FName> LastCompiledPackages;
	int32 NumRebuildMismatches = 0;
};

// Accumulates per-phase wall time from the compiler's build statistics and mirrors each phase into the CPU trace.
struct FPhaseTimer
{
	double StartSeconds[NumBuildPhases] = {};
	double TotalMilliseconds[NumBuildPhases] = {};
#if CPUPROFILERTRACE_ENABLED
	TOptional<FCpuProfilerTrace::FDynamicEventScope> TraceScope;
#endif

	void Handle(const uLang::SBuildEventInfo& EventInfo)
	{
		if (EventInfo.Type != uLang::EBuildEvent::PhaseStarted && EventInfo.Type != uLang::EBuildEvent::PhaseCompleted)
		{
			return;
		}
		const int32 Phase = static_cast<int32>(EventInfo.Int32);
		if (Phase < 0 || Phase >= NumBuildPhases)
		{
			return;
		}
		if (EventInfo.Type == uLang::EBuildEvent::PhaseStarted)
		{
			StartSeconds[Phase] = FPlatformTime::Seconds();
#if CPUPROFILERTRACE_ENABLED
			TraceScope.Emplace(TraceNames[Phase], true);
#endif
		}
		else
		{
			TotalMilliseconds[Phase] += (FPlatformTime::Seconds() - StartSeconds[Phase]) * 1000.0;
#if CPUPROFILERTRACE_ENABLED
			TraceScope.Reset();
#endif
		}
	}
};

struct FBuildSample
{
	double Metrics[NumMetrics] = {};
	int32 NumPackagesToCompile = 0;
	int32 NumErrors = 0;
	TSet<FName> CompiledPackages;
};

struct FBenchSession
{
	explicit FBenchSession(const IBenchmarkProject& InProject)
		: Project(InProject)
	{
	}

	const IBenchmarkProject& Project;
	TSharedPtr<ISolarisIde> Ide;
};

AUTORTFM_DISABLE FSolIdeConfig MakeIdeConfig()
{
	return FSolIdeConfig{
		.Flags = ESolIdeFlags::WithPackageUsage | ESolIdeFlags::WithAssetUsage,
		.VersePath = "/Verse.org/VerseTests",
		.VerseScope = uLang::EVerseScope::InternalAPI,
		.VerseVersion = Verse::Version::LatestUnstable,
		.bAllowExperimental = true,
	};
}

double GetMedian(TArray<double> Values)
{
	if (Values.IsEmpty())
	{
		return 0.0;
	}
	Values.Sort();
	const int32 Middle = Values.Num() / 2;
	return Values.Num() % 2 == 1 ? Values[Middle] : 0.5 * (Values[Middle - 1] + Values[Middle]);
}

double GetMinimum(const TArray<double>& Values)
{
	double Minimum = Values.IsEmpty() ? 0.0 : Values[0];
	for (const double Value : Values)
	{
		Minimum = FMath::Min(Minimum, Value);
	}
	return Minimum;
}

void PrintLine(const FString& Line)
{
	puts(TCHAR_TO_UTF8(*Line));
}

// Mirrors the incremental flow of VerseTestScriptCmd's AdvanceIncrementalPhase so the bench measures the same path
// the editor takes when a user edits a package.
AUTORTFM_DISABLE bool RunBuild(FBenchSession& Session, const FStepDefinition& Step, FBuildSample& OutSample)
{
	ISolarisModule& SolarisModule = ISolarisModule::Get();

	if (Step.bColdBuild)
	{
		// Destroy the previous dev environment BEFORE constructing the new one. FSolarisIde's constructor snapshots the
		// currently-registered post-sem-analysis injections (GetModularFeaturesOfType) into its build manager and holds
		// them by strong ref. An IDE created while the previous one is still alive would capture the previous IDE's
		// FAssetUsageInjection (WithAssetUsage); when the old IDE is then freed, that captured injection's raw Owner
		// pointer dangles and the new IDE's BuildAll invokes it -> use-after-free crash in FAssetUsageInjection::Ingest.
		// Resetting first guarantees the old IDE (and its injection registration) is gone before the new one snapshots.
		Session.Ide.Reset();
		Session.Ide = SolarisModule.MakeDevEnvironment(MakeIdeConfig());
		// Release only source packages so the cold build recompiles them; external (digest) packages stay resident.
		const TArray<FName> SourcePackageNames = Session.Project.GetSourcePackageNames().Array();
		SolarisModule.GetRuntime()->ReleasePackage(SourcePackageNames);
	}

	FSolIdeBuildSettings Settings;
	Settings.LinkSettings = uLang::SBuildParams::ELinkParam::RequireComplete;
	// Match the editor's limits (read from the same CVars) so real captured projects compile with their actual budgets.
	Settings.MaxNumPersistentVars = Verse::CVarMaxNumPersistentVars.GetValueOnAnyThread();
	Settings.MaxNumConcreteEntitlementSubclasses = Verse::CVarMaxNumConcreteEntitlementSubclasses.GetValueOnAnyThread();
	Settings.bGenerateAutoRTFMBytecode = bGenerateAutoRTFMBytecode;
	const uLang::SBuildParams BuildParams{
		._bGenerateDigests = true,
		._bGenerateCode = true,
		._bGenerateAutoRTFMBytecode = Settings.bGenerateAutoRTFMBytecode};

	FPhaseTimer PhaseTimer;
	int32 NumErrors = 0;
	const TSharedRef<ISolarisIdeDiagnostics> Diagnostics = MakeIdeDiagnostics(
		[&NumErrors](const FSolDiagnostic& Diagnostic)
		{
			if (Diagnostic.Info.Severity <= ::ELogVerbosity::Error)
			{
				if (++NumErrors <= MaxLoggedDiagnostics)
				{
					PrintLine(FString::Printf(TEXT("  diagnostic V%u at %s(%d): %s"),
						static_cast<uint32>(Diagnostic.Info.ReferenceCode),
						*Diagnostic.Location.FilePath,
						Diagnostic.Location.RowSpan.X,
						*Diagnostic.Info.Message));
				}
			}
		},
		[&PhaseTimer](const uLang::SBuildEventInfo& EventInfo) { PhaseTimer.Handle(EventInfo); });

	const double TotalStartSeconds = FPlatformTime::Seconds();

	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Step.Name);

	double StageStartSeconds = FPlatformTime::Seconds();
	TOptional<TSharedRef<ISolIdeSourceProject>> SourceProject;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(TEXT("Verse.CreateSource"));
		SourceProject = Session.Project.CreateSourceProject(Step.Edit, Diagnostics);
	}
	OutSample.Metrics[MetricCreateSource] = (FPlatformTime::Seconds() - StageStartSeconds) * 1000.0;
	if (!SourceProject)
	{
		OutSample.NumErrors = NumErrors;
		return false;
	}
	Session.Ide->SetSourceProject(*SourceProject);

	StageStartSeconds = FPlatformTime::Seconds();
	ISolarisModule::FIncrementalizeOutcome Outcome;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(TEXT("Verse.Incrementalize"));
		OutSample.NumPackagesToCompile = SolarisModule.IncrementalizeProjectSource(
			*SourceProject,
			BuildParams,
			ISolarisModule::EBuildMode::Incremental,
			&Outcome,
			&Diagnostics.Get(),
			/*bReplayCachedStatistics =*/true);
	}
	OutSample.Metrics[MetricIncrementalize] = (FPlatformTime::Seconds() - StageStartSeconds) * 1000.0;

	bool bBuildSucceeded = true;
	if (OutSample.NumPackagesToCompile > 0)
	{
		StageStartSeconds = FPlatformTime::Seconds();
		{
			TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(TEXT("Verse.BuildAll"));
			bBuildSucceeded = Session.Ide->BuildAll(Settings, Diagnostics);
		}
		OutSample.Metrics[MetricBuildAll] = (FPlatformTime::Seconds() - StageStartSeconds) * 1000.0;
	}

	OutSample.Metrics[MetricTotal] = (FPlatformTime::Seconds() - TotalStartSeconds) * 1000.0;
	for (int32 Phase = 0; Phase < NumBuildPhases; ++Phase)
	{
		OutSample.Metrics[MetricFirstPhase + Phase] = PhaseTimer.TotalMilliseconds[Phase];
	}

	for (const TPair<FName, ISolarisModule::EPackageIncrementalOutcome>& Pair : Outcome.PackageOutcomes)
	{
		if (Pair.Value == ISolarisModule::EPackageIncrementalOutcome::WillBeCompiled)
		{
			OutSample.CompiledPackages.Add(Pair.Key);
		}
	}
	OutSample.NumErrors = NumErrors;
	return bBuildSucceeded && NumErrors == 0;
}

// Checks the compiled set against a band: every "required" package must recompile and nothing outside "allowed" may.
// Only source packages are considered; external (digest) packages never compile.
bool MatchesExpectedRebuildSet(const IBenchmarkProject& Project, EExpectedRebuild Expected, const TSet<FName>& Compiled, FString& OutMismatch)
{
	const TSet<FName>& SourceNames = Project.GetSourcePackageNames();
	const FName TargetName = Project.GetEditTargetName();
	const TSet<FName>& Dependents = Project.GetEditTargetDependents();

	TSet<FName> Required;
	TSet<FName> Allowed;
	switch (Expected)
	{
	case EExpectedRebuild::All:
		Required = SourceNames;
		Allowed = SourceNames;
		break;
	case EExpectedRebuild::None:
		break;
	case EExpectedRebuild::SharedToDependents:
		Required.Add(TargetName);
		Allowed.Add(TargetName);
		Allowed.Append(Dependents);
		break;
	case EExpectedRebuild::SharedAndDependents:
		Required.Add(TargetName);
		Required.Append(Dependents);
		Allowed = Required;
		break;
	}

	int32 NumForbiddenCompiled = 0;
	int32 NumRequiredSkipped = 0;
	for (const FName& SourceName : SourceNames)
	{
		const bool bCompiled = Compiled.Contains(SourceName);
		if (bCompiled && !Allowed.Contains(SourceName))
		{
			++NumForbiddenCompiled;
		}
		else if (!bCompiled && Required.Contains(SourceName))
		{
			++NumRequiredSkipped;
		}
	}

	OutMismatch = FString::Printf(TEXT("required %d, allowed %d, %d forbidden compiled, %d required skipped"),
		Required.Num(), Allowed.Num(), NumForbiddenCompiled, NumRequiredSkipped);
	return NumForbiddenCompiled == 0 && NumRequiredSkipped == 0;
}

FString MakeResultsJson(const IBenchmarkProject& Project, const TArray<FStepDefinition>& Steps, const TArray<FStepResult>& Results, int32 Iterations, int32 Warmup)
{
	FString Json;
	Json += TEXT("{\n");
	Json += FString::Printf(TEXT("  \"project\": \"%s\",\n  \"iterations\": %d,\n  \"warmup\": %d,\n"), *Project.GetName(), Iterations, Warmup);
	Json += FString::Printf(TEXT("  \"packages\": %d,\n  \"functions\": %d,\n  \"assets\": %d,\n"),
		Project.GetPackageCount(), Project.GetFunctionCount(), Project.GetAssetCount());
	Json += TEXT("  \"scenarios\": [\n");
	for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex)
	{
		const FStepResult& Result = Results[StepIndex];
		Json += FString::Printf(TEXT("    {\n      \"name\": \"%s\",\n      \"compiled_packages\": %d,\n      \"rebuild_mismatches\": %d,\n      \"metrics\": {\n"),
			Steps[StepIndex].Name, Result.LastCompiledPackages.Num(), Result.NumRebuildMismatches);
		for (int32 Metric = 0; Metric < NumMetrics; ++Metric)
		{
			FString SamplesText;
			for (int32 SampleIndex = 0; SampleIndex < Result.Samples[Metric].Num(); ++SampleIndex)
			{
				SamplesText += FString::Printf(TEXT("%s%.3f"), SampleIndex > 0 ? TEXT(", ") : TEXT(""), Result.Samples[Metric][SampleIndex]);
			}
			Json += FString::Printf(TEXT("        \"%s\": {\"median_ms\": %.3f, \"min_ms\": %.3f, \"samples_ms\": [%s]}%s\n"),
				MetricNames[Metric],
				GetMedian(Result.Samples[Metric]),
				GetMinimum(Result.Samples[Metric]),
				*SamplesText,
				Metric + 1 < NumMetrics ? TEXT(",") : TEXT(""));
		}
		Json += FString::Printf(TEXT("      }\n    }%s\n"), StepIndex + 1 < Steps.Num() ? TEXT(",") : TEXT(""));
	}
	Json += TEXT("  ]\n}\n");
	return Json;
}

void PrintResultsTable(const IBenchmarkProject& Project, const TArray<FStepDefinition>& Steps, const TArray<FStepResult>& Results, int32 Iterations, int32 Warmup)
{
	TStringBuilder<4096> Table;
	Table.Appendf(TEXT("\n[%s] %d packages, %d functions, %d assets, %d warmup + %d timed iterations (ms)\n"),
		*Project.GetName(), Project.GetPackageCount(), Project.GetFunctionCount(), Project.GetAssetCount(), Warmup, Iterations);

	// Width the per-metric columns to the longest metric name so the header labels and the data below them line up.
	// Some names ("Incrementalize", "SemanticAnalysis") exceed a fixed 12-wide field and would otherwise overflow it,
	// shifting every column to their right out of alignment with the numeric rows. Right-justify by manual padding
	// rather than a "%*" printf width: FString::Printf does not reliably support the dynamic-width specifier.
	int32 MetricColumnWidth = 10;
	for (int32 Metric = MetricCreateSource; Metric < NumMetrics; ++Metric)
	{
		MetricColumnWidth = FMath::Max(MetricColumnWidth, FCString::Strlen(MetricNames[Metric]));
	}
	const auto RightJustified = [MetricColumnWidth](const FString& Cell)
	{
		return FString::ChrN(FMath::Max(0, MetricColumnWidth - Cell.Len()), TEXT(' ')) + Cell;
	};

	Table.Appendf(TEXT("%-26s %8s %10s %10s"), TEXT("scenario"), TEXT("compiled"), TEXT("total med"), TEXT("total min"));
	for (int32 Metric = MetricCreateSource; Metric < NumMetrics; ++Metric)
	{
		Table << TEXT(' ') << RightJustified(MetricNames[Metric]);
	}

	for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex)
	{
		const FStepResult& Result = Results[StepIndex];
		Table.Appendf(TEXT("\n%-26s %8d %10.1f %10.1f"),
			Steps[StepIndex].Name,
			Result.LastCompiledPackages.Num(),
			GetMedian(Result.Samples[MetricTotal]),
			GetMinimum(Result.Samples[MetricTotal]));
		for (int32 Metric = MetricCreateSource; Metric < NumMetrics; ++Metric)
		{
			Table << TEXT(' ') << RightJustified(FString::Printf(TEXT("%.1f"), GetMedian(Result.Samples[Metric])));
		}
	}

	// The log reaches the console separately from the CRT stdout stream PrintLine uses, so lines other threads have
	// buffered would otherwise land between the rows. Drain them first, then emit the whole table in one write.
	GLog->Flush();
	PrintLine(FString(Table.ToView()));
	fflush(stdout);
}

TArray<FStepDefinition> MakeScenarios(bool bColdOnly)
{
	// Nonce varies per scenario so each applied edit changes the target's source fingerprint (and, for Api edits, its
	// digest). settled_* steps reuse the prior scenario's exact edit so the source matches the last build and nothing
	// recompiles. ColdOnly keeps to the two scenarios that apply no source edit.
	TArray<FStepDefinition> Steps{
		{TEXT("cold"), FBenchEdit{EBenchEditKind::None, 0}, true, EExpectedRebuild::All},
		{TEXT("settled_noop"), FBenchEdit{EBenchEditKind::None, 0}, false, EExpectedRebuild::None},
	};
	if (bColdOnly)
	{
		return Steps;
	}
	Steps.Append({
		{TEXT("body_change"), FBenchEdit{EBenchEditKind::NonApi, 1}, false, EExpectedRebuild::SharedToDependents},
		{TEXT("settled_after_body"), FBenchEdit{EBenchEditKind::NonApi, 1}, false, EExpectedRebuild::None},
		{TEXT("steady_body_change"), FBenchEdit{EBenchEditKind::NonApi, 2}, false, EExpectedRebuild::SharedToDependents},
		{TEXT("interface_change"), FBenchEdit{EBenchEditKind::Api, 1}, false, EExpectedRebuild::SharedAndDependents},
		{TEXT("settled_after_interface"), FBenchEdit{EBenchEditKind::Api, 1}, false, EExpectedRebuild::None},
	});
	return Steps;
}
} // namespace

AUTORTFM_DISABLE int32 RunVerseCompileBenchmark(const IBenchmarkProject& Project, const FVerseCompileBenchRunOptions& Options)
{
	const int32 Iterations = FMath::Max(Options.Iterations, 1);
	const int32 Warmup = FMath::Max(Options.Warmup, 0);

	const TArray<FStepDefinition> Steps = MakeScenarios(Options.bColdOnly);
	TArray<FStepResult> Results;
	Results.SetNum(Steps.Num());

	FBenchSession Session(Project);

	int32 NumFailures = 0;
	for (int32 Iteration = 0; Iteration < Warmup + Iterations; ++Iteration)
	{
		const bool bTimed = Iteration >= Warmup;
		PrintLine(FString::Printf(TEXT("[%s] %s iteration %d/%d"), *Project.GetName(),
			bTimed ? TEXT("timed") : TEXT("warmup"),
			bTimed ? Iteration - Warmup + 1 : Iteration + 1, bTimed ? Iterations : Warmup));

		for (int32 StepIndex = 0; StepIndex < Steps.Num(); ++StepIndex)
		{
			const FStepDefinition& Step = Steps[StepIndex];
			FBuildSample Sample;
			if (!RunBuild(Session, Step, Sample))
			{
				PrintLine(FString::Printf(TEXT("  FAILED: build failed in scenario '%s' (%d errors)"), Step.Name, Sample.NumErrors));
				return NumFailures + 1;
			}

			FString Mismatch;
			if (!MatchesExpectedRebuildSet(Project, Step.Expected, Sample.CompiledPackages, Mismatch))
			{
				PrintLine(FString::Printf(TEXT("  FAILED: unexpected rebuild set in scenario '%s': %s"), Step.Name, *Mismatch));
				++Results[StepIndex].NumRebuildMismatches;
				++NumFailures;
			}

			if (bTimed)
			{
				for (int32 Metric = 0; Metric < NumMetrics; ++Metric)
				{
					Results[StepIndex].Samples[Metric].Add(Sample.Metrics[Metric]);
				}
			}
			Results[StepIndex].LastCompiledPackages = MoveTemp(Sample.CompiledPackages);
		}
	}

	PrintResultsTable(Project, Steps, Results, Iterations, Warmup);
	const FString JsonPath = FPaths::Combine(Options.JsonDir, Project.GetName() + TEXT(".json"));
	IFileManager::Get().MakeDirectory(*Options.JsonDir, /*Tree =*/true);
	if (FFileHelper::SaveStringToFile(MakeResultsJson(Project, Steps, Results, Iterations, Warmup), *JsonPath))
	{
		PrintLine(FString::Printf(TEXT("Wrote %s"), *JsonPath));
	}
	else
	{
		PrintLine(FString::Printf(TEXT("Failed to write %s"), *JsonPath));
		++NumFailures;
	}

	Session.Ide.Reset();
	return NumFailures;
}
