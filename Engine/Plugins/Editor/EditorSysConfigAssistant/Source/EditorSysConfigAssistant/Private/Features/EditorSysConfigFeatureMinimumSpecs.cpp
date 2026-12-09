// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigFeatureMinimumSpecs.h"

#include "AnalyticsSessionSummaryManager.h"
#include "Async/Async.h"
#include "CoreGlobals.h"
#include "DynamicRHI.h"
#include "EngineAnalytics.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/IAnalyticsPropertyStore.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CString.h"
#include "RHIGlobals.h"
#include "RHIStats.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsOSVersionNumbers.h"
#include "Windows/WindowsPlatformMisc.h"
#endif

#define LOCTEXT_NAMESPACE "EditorSysConfigFeatureMinimumSpecs"

namespace UE::EditorSysConfigAssistant::Private
{
	namespace MinimumSpecsAnalyticsProperties
	{
		/**
		 * Increment this whenever a key is added, removed, or changes how it is measured, so a query can tell which
		 * shape of data an editor produced.
		 *     - V1 -> initial version
		 */
		constexpr uint32 SchemaVersion = 1;

		static const TAnalyticsProperty<uint32> Version = TEXT("SysConfig_MinimumSpecs_Version");
		static const TAnalyticsProperty<FString> Status = TEXT("SysConfig_MinimumSpecs_Status");
		static const TAnalyticsProperty<int32> MinimumMemoryGB = TEXT("SysConfig_MinimumSpecs_MinimumMemoryGB");
		static const TAnalyticsProperty<int32> RecommendedMemoryGB = TEXT("SysConfig_MinimumSpecs_RecommendedMemoryGB");
		static const TAnalyticsProperty<bool> MemoryBelowMinimum = TEXT("SysConfig_MinimumSpecs_MemoryBelowMinimum");
		static const TAnalyticsProperty<bool> MemoryBelowRecommended = TEXT("SysConfig_MinimumSpecs_MemoryBelowRecommended");
		static const TAnalyticsProperty<int32> RecommendedVideoMemoryGB = TEXT("SysConfig_MinimumSpecs_RecommendedVideoMemoryGB");
		static const TAnalyticsProperty<bool> VideoMemoryBelowRecommended = TEXT("SysConfig_MinimumSpecs_VideoMemoryBelowRecommended");
		static const TAnalyticsProperty<bool> VideoMemoryUnknown = TEXT("SysConfig_MinimumSpecs_VideoMemoryUnknown");
		static const TAnalyticsProperty<bool> VideoMemorySkippedIntegratedGPU = TEXT("SysConfig_MinimumSpecs_VideoMemorySkippedIntegratedGPU");
		static const TAnalyticsProperty<int32> RecommendedCPUCores = TEXT("SysConfig_MinimumSpecs_RecommendedCPUCores");
		static const TAnalyticsProperty<bool> CPUCoresBelowRecommended = TEXT("SysConfig_MinimumSpecs_CPUCoresBelowRecommended");
		static const TAnalyticsProperty<bool> OSBelowRecommended = TEXT("SysConfig_MinimumSpecs_OSBelowRecommended");
		static const TAnalyticsProperty<bool> OSUnknown = TEXT("SysConfig_MinimumSpecs_OSUnknown");
	}

	/**
	 * Finds the minimum monthly revision (UBR) that is required for an exact build, parsed from a
	 * "build:revision,build:revision" string. A build with no entry (for example any Windows 11 build) has no
	 * revision requirement, so this returns false and the caller skips the revision check. An entry whose revision
	 * does not parse is treated the same way.
	 *
	 * For example, RecommendedWindowsBuildRevisions="18363:1350,19041:789,19042:789" requires revision 1350 on build
	 * 18363 and revision 789 on builds 19041 and 19042. Those builds are Windows 10 versions 1909, 2004 and 20H2.
	 */
	static bool FindRequiredRevisionForBuild(const FString& RevisionSpec, uint32 Build, uint32& OutRevision)
	{
		TArray<FString> Entries;
		RevisionSpec.ParseIntoArray(Entries, TEXT(","));
		for (const FString& Entry : Entries)
		{
			FString BuildPart;
			FString RevisionPart;
			if (Entry.Split(TEXT(":"), &BuildPart, &RevisionPart))
			{
				uint32 EntryBuild = 0;
				LexFromString(EntryBuild, *BuildPart.TrimStartAndEnd());
				if (EntryBuild == Build)
				{
					OutRevision = 0;
					LexFromString(OutRevision, *RevisionPart.TrimStartAndEnd());
					return OutRevision > 0;
				}
			}
		}
		return false;
	}
}

FEditorSysConfigFeatureMinimumSpecs::FEditorSysConfigFeatureMinimumSpecs()
{
	// Turning editor analytics off destroys the summary manager and turning it back on builds a new one. The store
	// is therefore acquired from these delegates rather than once for the feature's lifetime.
	AnalyticsInitializedHandle = FEngineAnalytics::OnInitializeEngineAnalytics.AddRaw(this, &FEditorSysConfigFeatureMinimumSpecs::OnAnalyticsInitialized);
	AnalyticsShutdownHandle = FEngineAnalytics::OnShutdownEngineAnalytics.AddRaw(this, &FEditorSysConfigFeatureMinimumSpecs::OnAnalyticsShutdown);

	if (FEngineAnalytics::IsAvailable())
	{
		// Analytics came up before this feature was constructed, so OnInitializeEngineAnalytics has already fired.
		OnAnalyticsInitialized();
	}
}

FEditorSysConfigFeatureMinimumSpecs::~FEditorSysConfigFeatureMinimumSpecs()
{
	FEngineAnalytics::OnInitializeEngineAnalytics.Remove(AnalyticsInitializedHandle);
	FEngineAnalytics::OnShutdownEngineAnalytics.Remove(AnalyticsShutdownHandle);
}

void FEditorSysConfigFeatureMinimumSpecs::OnAnalyticsInitialized()
{
	// The key set is small and fixed, so a small reservation covers it.
	constexpr uint32 ReservedFileCapacity = 1024;
	AnalyticsStore = FEngineAnalytics::GetSummaryManager().MakeStore(ReservedFileCapacity);

	// The check can have run while analytics was off, so its result is reported now.
	WriteCheckResultToSessionSummary();
}

void FEditorSysConfigFeatureMinimumSpecs::OnAnalyticsShutdown()
{
	AnalyticsStore.Reset();
}

void FEditorSysConfigFeatureMinimumSpecs::WriteCheckResultToSessionSummary()
{
	using namespace UE::EditorSysConfigAssistant::Private;

	if (!AnalyticsStore.IsValid() || !LastCheckResult.IsSet())
	{
		return;
	}

	IAnalyticsPropertyStore* Store = AnalyticsStore.Get();

	// Only the verdicts and the thresholds they were judged against are written here.
	// The measured memory, video memory and core counts are already sent by FEngineAnalytics::AppendMachineStats
	MinimumSpecsAnalyticsProperties::Version.Set(Store, MinimumSpecsAnalyticsProperties::SchemaVersion);
	MinimumSpecsAnalyticsProperties::Status.Set(Store, LexToString(LastCheckResult->Status));
	MinimumSpecsAnalyticsProperties::MinimumMemoryGB.Set(Store, LastCheckResult->MinimumMemoryGB);
	MinimumSpecsAnalyticsProperties::RecommendedMemoryGB.Set(Store, LastCheckResult->RecommendedMemoryGB);
	MinimumSpecsAnalyticsProperties::MemoryBelowMinimum.Set(Store, LastCheckResult->bMemoryBelowMinimum);
	MinimumSpecsAnalyticsProperties::MemoryBelowRecommended.Set(Store, LastCheckResult->bMemoryBelowRecommended);
	MinimumSpecsAnalyticsProperties::RecommendedVideoMemoryGB.Set(Store, LastCheckResult->RecommendedVideoMemoryGB);
	MinimumSpecsAnalyticsProperties::VideoMemoryBelowRecommended.Set(Store, LastCheckResult->bVideoMemoryBelowRecommended);
	MinimumSpecsAnalyticsProperties::VideoMemoryUnknown.Set(Store, LastCheckResult->bVideoMemoryUnknown);
	MinimumSpecsAnalyticsProperties::VideoMemorySkippedIntegratedGPU.Set(Store, LastCheckResult->bVideoMemorySkippedIntegratedGPU);
	MinimumSpecsAnalyticsProperties::RecommendedCPUCores.Set(Store, LastCheckResult->RecommendedCPUCores);
	MinimumSpecsAnalyticsProperties::CPUCoresBelowRecommended.Set(Store, LastCheckResult->bCPUCoresBelowRecommended);
	MinimumSpecsAnalyticsProperties::OSBelowRecommended.Set(Store, LastCheckResult->bOSBelowRecommended);
	MinimumSpecsAnalyticsProperties::OSUnknown.Set(Store, LastCheckResult->bOSUnknown);

	Store->Flush();
}

void FEditorSysConfigFeatureMinimumSpecs::ReportMinimumSpecsToCrashContext()
{
	if (!LastCheckResult.IsSet())
	{
		return;
	}

	FGenericCrashContext::SetEngineData(TEXT("SysConfig.MinimumSpecs.MemoryBelowMinimum"), LastCheckResult->bMemoryBelowMinimum ? TEXT("true") : TEXT("false"));
	FGenericCrashContext::SetEngineData(TEXT("SysConfig.MinimumSpecs.MemoryBelowRecommended"), LastCheckResult->bMemoryBelowRecommended ? TEXT("true") : TEXT("false"));
	FGenericCrashContext::SetEngineData(TEXT("SysConfig.MinimumSpecs.VideoMemoryBelowRecommended"), LastCheckResult->bVideoMemoryBelowRecommended ? TEXT("true") : TEXT("false"));
}

FText FEditorSysConfigFeatureMinimumSpecs::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "System Specifications");
}

FText FEditorSysConfigFeatureMinimumSpecs::GetDisplayDescription() const
{
	// Using a "doc" link so a redirect can point it to another specifications page
	return LOCTEXT("DisplayDescription",
		"Checks this machine against the hardware specifications recommended for developing with the Unreal Editor, "
		"covering memory, video memory, CPU, and operating system. "
		"<a id=\"doc\" href=\"hardware-and-software-specifications-for-unreal-engine\">Learn more</>");
}

FGuid FEditorSysConfigFeatureMinimumSpecs::GetVersion() const
{
	static constexpr FGuid VersionGuid(0x2b8e4f19, 0x6c3a4d72, 0x91f5b0e8, 0x3d7a26c4);
	return VersionGuid;
}

EEditorSysConfigFeatureRemediationFlags FEditorSysConfigFeatureMinimumSpecs::GetRemediationFlags() const
{
	return EEditorSysConfigFeatureRemediationFlags::NoAutomatedRemediation;
}

void FEditorSysConfigFeatureMinimumSpecs::PerformSystemCheck()
{
	CheckStatus = EEditorSysConfigStatus::Pending;
	BroadcastOnChanged();

	// RunCheck reads GConfig and RHI globals, so it must stay on the game thread. It runs on the next game tick
	// so the card shows Pending until the result is ready.
	const FGuid Version = GetVersion();
	Async(EAsyncExecution::TaskGraphMainTick, [Version]()
	{
		if (IEditorSysConfigFeature* Feature = IEditorSysConfigFeature::FindRegisteredByVersion(Version))
		{
			static_cast<FEditorSysConfigFeatureMinimumSpecs*>(Feature)->RunCheck();
		}
	});
}

void FEditorSysConfigFeatureMinimumSpecs::RunCheck()
{
	using namespace UE::EditorSysConfigAssistant::Private;

	const FString Section = FString::Printf(TEXT("EditorRecommendedSpecs %s"), ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()));

	EEditorSysConfigStatus Status = EEditorSysConfigStatus::Pass;
	FMinimumSpecsCheckResult Result;

	const FString PassGlyph = TEXT("\u2713"); // Checkmark
	const FString WarningGlyph = TEXT("\u2717"); // Ballot
	const FString FailGlyph = TEXT("\u2718"); // Heavy Ballot
	const FString NoteGlyph = TEXT("\u2717"); // Ballot

	TArray<FString> Lines;
	auto AddLine = [&Lines](const FString& Glyph, const FText& Text)
	{
		Lines.Add(FString::Printf(TEXT("%s  %s"), *Glyph, *Text.ToString()));
	};

	// --- Check for CPU cores
	const int32 CPUCores = FPlatformMisc::NumberOfCores();
	GConfig->GetInt(*Section, TEXT("RecommendedCPUPhysicalCores"), Result.RecommendedCPUCores, GHardwareIni);
	if (Result.RecommendedCPUCores > 0)
	{
		if (CPUCores < Result.RecommendedCPUCores)
		{
			Result.bCPUCoresBelowRecommended = true;
			Status = FMath::Max(Status, EEditorSysConfigStatus::Warning);
			AddLine(WarningGlyph, FText::Format(
				LOCTEXT("CoresWarn", "CPU cores:  {0}  ({1} recommended)"),
				FText::AsNumber(CPUCores),
				FText::AsNumber(Result.RecommendedCPUCores)
			));
		}
		else
		{
			AddLine(PassGlyph, FText::Format(
				LOCTEXT("CoresPass", "CPU cores:  {0}"),
				FText::AsNumber(CPUCores)
			));
		}
	}

	// --- Check for RAM
	const int32 MemoryGB = static_cast<int32>(FPlatformMemory::GetPhysicalGBRam());
	GConfig->GetInt(*Section, TEXT("MinimumMemoryGB"), Result.MinimumMemoryGB, GHardwareIni);
	GConfig->GetInt(*Section, TEXT("RecommendedMemoryGB"), Result.RecommendedMemoryGB, GHardwareIni);
	if (Result.MinimumMemoryGB > 0 && MemoryGB < Result.MinimumMemoryGB)
	{
		Result.bMemoryBelowMinimum = true;
		Result.bMemoryBelowRecommended = Result.RecommendedMemoryGB > 0;
		Status = EEditorSysConfigStatus::Fail;
		AddLine(FailGlyph, FText::Format(
			LOCTEXT("MemoryFail", "Memory:  {0} GB  (minimum {1} GB)"),
			FText::AsNumber(MemoryGB),
			FText::AsNumber(Result.MinimumMemoryGB)
		));
	}
	else if (Result.RecommendedMemoryGB > 0)
	{
		if (MemoryGB < Result.RecommendedMemoryGB)
		{
			Result.bMemoryBelowRecommended = true;
			Status = FMath::Max(Status, EEditorSysConfigStatus::Warning);
			AddLine(WarningGlyph, FText::Format(
				LOCTEXT("MemoryWarn", "Memory:  {0} GB  ({1} GB recommended)"),
				FText::AsNumber(MemoryGB),
				FText::AsNumber(Result.RecommendedMemoryGB)
			));
		}
		else
		{
			AddLine(PassGlyph, FText::Format(
				LOCTEXT("MemoryPass", "Memory:  {0} GB"),
				FText::AsNumber(MemoryGB)
			));
		}
	}

	// --- Check for VRAM
	FTextureMemoryStats TextureMemoryStats;
	// GRHIGlobals.GpuInfo.DedicatedVideoMemory is only filled by D3D11/12. RHIGetTextureMemoryStats is the cross-platform query.
	RHIGetTextureMemoryStats(TextureMemoryStats);
	const int64 DedicatedVideoMemory = TextureMemoryStats.DedicatedVideoMemory;

	GConfig->GetInt(*Section, TEXT("RecommendedVideoMemoryGB"), Result.RecommendedVideoMemoryGB, GHardwareIni);
	if (Result.RecommendedVideoMemoryGB > 0)
	{
		if (GRHIDeviceIsIntegrated)
		{
			// An integrated GPU reports most of the system memory as its heap, so a VRAM threshold would pass for
			// the wrong reason. The GPU is still correctly identified.
			Result.bVideoMemorySkippedIntegratedGPU = true;
			AddLine(NoteGlyph, LOCTEXT("VideoIntegrated", "Video memory:  shared with system memory on an integrated GPU"));
		}
		else if (DedicatedVideoMemory > 0)
		{
			constexpr int64 BytesPerGigabyte = static_cast<int64>(1024) * 1024 * 1024;
			// A GPU reports slightly less than its nominal capacity, so truncating would call an 8 GB card 7 GB.
			const int32 VideoMemoryGB = static_cast<int32>(FMath::DivideAndRoundNearest(DedicatedVideoMemory, BytesPerGigabyte));
			if (VideoMemoryGB < Result.RecommendedVideoMemoryGB)
			{
				Result.bVideoMemoryBelowRecommended = true;
				Status = FMath::Max(Status, EEditorSysConfigStatus::Warning);
				AddLine(WarningGlyph, FText::Format(
					LOCTEXT("VideoWarn", "Video memory:  {0} GB  ({1} GB recommended)"),
					FText::AsNumber(VideoMemoryGB),
					FText::AsNumber(Result.RecommendedVideoMemoryGB)
				));
			}
			else
			{
				AddLine(PassGlyph, FText::Format(
					LOCTEXT("VideoPass", "Video memory:  {0} GB"),
					FText::AsNumber(VideoMemoryGB)
				));
			}
		}
		else
		{
			Result.bVideoMemoryUnknown = true;
			Status = FMath::Max(Status, EEditorSysConfigStatus::Info);
			AddLine(NoteGlyph, FText::Format(
				LOCTEXT("VideoUnknown", "Video memory:  not detected  ({0} GB recommended)"),
				FText::AsNumber(Result.RecommendedVideoMemoryGB)
			));
		}
	}

	// --- Check for OS version
	FString OSVersionLabel;
	FString OSSubVersionLabel;
	FPlatformMisc::GetOSVersions(OSVersionLabel, OSSubVersionLabel);

	FString RecommendedOS;
	GConfig->GetString(*Section, TEXT("RecommendedOSVersion"), RecommendedOS, GHardwareIni);
	const FText OSText = FText::FromString(OSVersionLabel);
	const FText RecommendedOSText = FText::FromString(RecommendedOS);

	auto EmitOSResult = [&AddLine, &Status, &Result, &OSText, &RecommendedOSText, &PassGlyph, &WarningGlyph](bool bBelow)
	{
		Result.bOSBelowRecommended = bBelow;
		if (bBelow)
		{
			Status = FMath::Max(Status, EEditorSysConfigStatus::Warning);
			AddLine(WarningGlyph, FText::Format(
				LOCTEXT("OSWarn", "Operating system:  {0}  ({1} recommended)"),
				OSText,
				RecommendedOSText
			));
		}
		else
		{
			AddLine(PassGlyph, FText::Format(
				LOCTEXT("OSPass", "Operating system:  {0}"),
				OSText
			));
		}
	};

#if PLATFORM_WINDOWS
	// Windows: for some builds the published spec asks for a monthly revision (UBR) on top of the feature-update
	// build, so meeting the build number alone is not enough.
	int32 RecommendedWindowsBuildNumber = 0;
	GConfig->GetInt(*Section, TEXT("RecommendedWindowsBuildNumber"), RecommendedWindowsBuildNumber, GHardwareIni);

	FWindowsOSVersionNumbers WindowsVersion;
	const bool bReadWindowsBuild = FWindowsPlatformMisc::GetWindowsOSVersionNumbers(WindowsVersion);

	const uint32 CurrentBuild = WindowsVersion.BuildNumber;
	const uint32 CurrentRevision = WindowsVersion.UpdateBuildRevision;
	if (RecommendedWindowsBuildNumber > 0)
	{
		if (!bReadWindowsBuild || CurrentBuild == 0)
		{
			Result.bOSUnknown = true;
			Status = FMath::Max(Status, EEditorSysConfigStatus::Info);
			AddLine(NoteGlyph, LOCTEXT("OSUnknownWindows", "Operating system:  version could not be read."));
		}
		else if (CurrentBuild < static_cast<uint32>(RecommendedWindowsBuildNumber))
		{
			EmitOSResult(true);
		}
		else
		{
			FString RevisionSpec;
			GConfig->GetString(*Section, TEXT("RecommendedWindowsBuildRevisions"), RevisionSpec, GHardwareIni);
			uint32 RequiredRevision = 0;
			const bool bFoundRevision = FindRequiredRevisionForBuild(RevisionSpec, CurrentBuild, RequiredRevision);
			// A CurrentRevision of 0 means the registry value could not be read, so it is not treated as below the minimum.
			const bool bBelowRevision = bFoundRevision && CurrentRevision != 0 && CurrentRevision < RequiredRevision;
			EmitOSResult(bBelowRevision);
		}
	}
#elif PLATFORM_MAC
	// Mac: NSProcessInfo exposes a structured version, so IsOSAtLeastVersion is an exact >= test on major.minor.
	int32 RecommendedMacOSMajorVersion = 0;
	int32 RecommendedMacOSMinorVersion = 0;
	GConfig->GetInt(*Section, TEXT("RecommendedMacOSMajorVersion"), RecommendedMacOSMajorVersion, GHardwareIni);
	GConfig->GetInt(*Section, TEXT("RecommendedMacOSMinorVersion"), RecommendedMacOSMinorVersion, GHardwareIni);
	if (RecommendedMacOSMajorVersion > 0)
	{
		const uint32 MacMinimumVersion[3] =
		{
			static_cast<uint32>(RecommendedMacOSMajorVersion),
			static_cast<uint32>(RecommendedMacOSMinorVersion),
			0
		};
		const uint32 UnusedVersion[3] = { 0, 0, 0 };
		EmitOSResult(!FPlatformMisc::IsOSAtLeastVersion(/*MacOS*/ MacMinimumVersion, /*IOS*/ UnusedVersion, /*TVOS*/ UnusedVersion));
	}
#elif PLATFORM_LINUX
	// Linux: GetOSVersion returns the /etc/os-release ID immediately followed by VERSION_ID (for example "ubuntu22.04").
	// Only the distribution named by RecommendedLinuxDistroId can be judged. Any other distribution is reported as
	// not checked, because version schemes are not comparable across distributions.
	FString RecommendedLinuxDistroId;
	FString RecommendedLinuxVersionId;
	GConfig->GetString(*Section, TEXT("RecommendedLinuxDistroId"), RecommendedLinuxDistroId, GHardwareIni);
	GConfig->GetString(*Section, TEXT("RecommendedLinuxVersionId"), RecommendedLinuxVersionId, GHardwareIni);
	if (!RecommendedLinuxDistroId.IsEmpty() && !RecommendedLinuxVersionId.IsEmpty())
	{
		const FString CurrentOS = FPlatformMisc::GetOSVersion();
		if (CurrentOS.StartsWith(RecommendedLinuxDistroId))
		{
			FString CurrentVersionId = CurrentOS.RightChop(RecommendedLinuxDistroId.Len());
			CurrentVersionId.ReplaceInline(TEXT("\""), TEXT(""));
			// VERSION_ID is YY.MM for Ubuntu, so a float compare orders releases correctly (.04 < .10).
			EmitOSResult(FCString::Atof(*CurrentVersionId) < FCString::Atof(*RecommendedLinuxVersionId));
		}
		else
		{
			Result.bOSUnknown = true;
			Status = FMath::Max(Status, EEditorSysConfigStatus::Info);
			AddLine(NoteGlyph, FText::Format(
				LOCTEXT("OSOtherDistro", "Operating system:  {0}  (recommended {1}; not checked for this distribution)"),
				OSText,
				RecommendedOSText
			));
		}
	}
#else
	// No verified OS-version comparison on this platform, so the OS is reported without a pass or fail.
	if (!RecommendedOS.IsEmpty())
	{
		Result.bOSUnknown = true;
		Status = FMath::Max(Status, EEditorSysConfigStatus::Info);
		AddLine(NoteGlyph, FText::Format(
			LOCTEXT("OSUnchecked", "Operating system:  {0}  (recommended {1}; not checked on this platform)"),
			OSText,
			RecommendedOSText
		));
	}
#endif

	const bool bNoThresholdsConfigured = Lines.IsEmpty();
	if (bNoThresholdsConfigured)
	{
		Status = FMath::Max(Status, EEditorSysConfigStatus::Info);
		AddLine(NoteGlyph, LOCTEXT("NoThresholds", "No recommended specifications are configured for this platform."));
	}

	CheckStatus = Status;

	if (Status == EEditorSysConfigStatus::Fail)
	{
		DisplayValue = LOCTEXT("ValueFail", "Below minimum specifications");
	}
	else if (Status == EEditorSysConfigStatus::Warning)
	{
		DisplayValue = LOCTEXT("ValueWarning", "Below recommended specifications");
	}
	else if (Status == EEditorSysConfigStatus::Info)
	{
		DisplayValue = bNoThresholdsConfigured
			? LOCTEXT("ValueNoThresholds", "No recommended specifications configured")
			: LOCTEXT("ValueIncomplete", "Some specifications could not be checked");
	}
	else
	{
		DisplayValue = LOCTEXT("ValuePass", "Meets recommended specifications");
	}

	StatusDescription = FText::FromString(FString::Join(Lines, TEXT("\n")));

	Result.Status = Status;
	LastCheckResult = Result;

	ReportMinimumSpecsToCrashContext();
	WriteCheckResultToSessionSummary();

	BroadcastOnChanged();
}

void FEditorSysConfigFeatureMinimumSpecs::ApplySysConfigChanges(TArray<FString>& OutElevatedCommands)
{
	// Hardware cannot be changed from within the editor, so there is no remediation to apply.
}

#undef LOCTEXT_NAMESPACE
