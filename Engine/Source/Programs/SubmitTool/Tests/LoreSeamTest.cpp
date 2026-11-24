// Copyright Epic Games, Inc. All Rights Reserved.

// Covers the seam that picks the Lore path at runtime: workspace detection from -root-dir, the
// command line rules that relax in a Lore workspace, and the Lore config layers.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "CommandLine/CmdLineParameters.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreWorkspace.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace LoreSeamTestHelpers
{
	// A scratch directory under the user temp dir, removed on scope exit. Never under EngineDir:
	// production's EngineDir is the install folder, so detection must not lean on it.
	struct FScratchRoot
	{
		FScratchRoot()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolLoreSeamTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
			// The host may have Lore switched off; these tests select it.
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), TEXT(""));
		}

		~FScratchRoot()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
			FPlatformMisc::SetEnvironmentVar(TEXT("SUBMITTOOL_DISABLE_LORE"), *SavedDisableLore);
		}

		FString SavedDisableLore = FPlatformMisc::GetEnvironmentVariable(TEXT("SUBMITTOOL_DISABLE_LORE"));

		void AddMarker(const TCHAR* InMarkerDir) const
		{
			FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(Path, InMarkerDir, TEXT("config.toml")));
		}

		FString Path;
	};

	const TCHAR* LoreRevisionHash = TEXT("c2076effc8a2c2f2049aff5ab821ccd358e8b5fbfbe90a3496cdbb97fece64f4");
}

GROUP_AFTER_ALL("LoreSeam")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::Workspace::Detects the .lore marker", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot Root;
	Root.AddMarker(TEXT(".lore"));
	CHECK(FLoreWorkspace::IsLoreWorkspace(Root.Path));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::Workspace::Detects the legacy .urc marker", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot Root;
	Root.AddMarker(TEXT(".urc"));
	CHECK(FLoreWorkspace::IsLoreWorkspace(Root.Path));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::Workspace::Rejects roots without a marker", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot Root;
	CHECK_FALSE(FLoreWorkspace::IsLoreWorkspace(Root.Path));

	// The marker is the config file, not the directory.
	IFileManager::Get().MakeDirectory(*FPaths::Combine(Root.Path, TEXT(".lore")), true);
	CHECK_FALSE(FLoreWorkspace::IsLoreWorkspace(Root.Path));

	CHECK_FALSE(FLoreWorkspace::IsLoreWorkspace(TEXT("")));
	CHECK_FALSE(FLoreWorkspace::IsLoreWorkspace(FPaths::Combine(Root.Path, TEXT("DoesNotExist"))));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::CommandLine::Lore mode follows -root-dir", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".lore"));
	FScratchRoot PlainRoot;

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().IsLoreMode());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().IsLoreMode());

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser"));
	CHECK_FALSE(FCmdLineParameters::Get().IsLoreMode());
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::CommandLine::Lore mode needs no Perforce arguments", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".lore"));
	FScratchRoot PlainRoot;

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -events-file=%s/events.ndjson"), *LoreRoot.Path, *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	// Outside a Lore workspace the Perforce arguments stay required.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *PlainRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::CommandLine::-revision takes a Lore revision and -cl stays Perforce", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".lore"));
	FScratchRoot PlainRoot;

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision %s"), *LoreRoot.Path, LoreRevisionHash));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision 789849"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision not-a-revision"), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision default"), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -revision="), *LoreRoot.Path));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	// -cl selects Perforce, even on a Lore root; a hash is no Perforce changelist.
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -cl %s"), *LoreRoot.Path, LoreRevisionHash));
	CHECK_FALSE(FCmdLineParameters::Get().IsLoreMode());
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	// -cl with an explicit Lore provider is refused rather than read as a revision.
	FCommandLine::Set(*FString::Printf(TEXT("-provider lore -root-dir=\"%s\" -cl 789849"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().IsLoreMode());
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	// -revision with Perforce selected is a parameter error.
	FCommandLine::Set(*FString::Printf(TEXT("-server perforce:9999 -client mycomputer -user testuser -root-dir=\"%s\" -revision %s"), *LoreRoot.Path, LoreRevisionHash));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-server perforce:9999 -client mycomputer -user testuser -root-dir=\"%s\" -revision %s"), *PlainRoot.Path, LoreRevisionHash));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl %s"), LoreRevisionHash));
	CHECK_FALSE(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(TEXT("-server perforce:9999 -client mycomputer -user testuser -cl 1234567"));
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-server perforce:9999 -client mycomputer -user testuser -root-dir=\"%s\" -cl 1234567"), *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::CommandLine::Revision id shape", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	CHECK(FCmdLineParameters::IsLoreRevisionId(LoreRevisionHash));
	CHECK(FCmdLineParameters::IsLoreRevisionId(TEXT("c2076eff")));
	CHECK_FALSE(FCmdLineParameters::IsLoreRevisionId(TEXT("c2076ef")));
	CHECK_FALSE(FCmdLineParameters::IsLoreRevisionId(FString(LoreRevisionHash) + TEXT("0")));
	CHECK_FALSE(FCmdLineParameters::IsLoreRevisionId(TEXT("default")));
	CHECK_FALSE(FCmdLineParameters::IsLoreRevisionId(TEXT("")));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::Config::Lore layers only for Lore roots", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".urc"));
	// A workspace that holds the Lore layer has its layers read from the workspace.
	FFileHelper::SaveStringToFile(TEXT("; test layer\n"), *FLoreWorkspace::GetPublicLayerFile(LoreRoot.Path));
	FScratchRoot PlainRoot;

	// The layers follow the provider selection, which reads -root-dir from the command line.
	TArray<FConfigLayer> Hierarchy;
	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *PlainRoot.Path));
	FLoreWorkspace::AppendConfigLayers(PlainRoot.Path, Hierarchy);
	FCommandLine::Set(TEXT(""));
	FLoreWorkspace::AppendConfigLayers(TEXT(""), Hierarchy);
	CHECK_EQUALS(TEXT("No Lore layer outside a Lore workspace"), Hierarchy.Num(), 0);

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\""), *LoreRoot.Path));
	FLoreWorkspace::AppendConfigLayers(LoreRoot.Path, Hierarchy);
	FCommandLine::Set(TEXT(""));
	REQUIRE(Hierarchy.Num() == 4);

	const FString ExpectedPaths[] = {
		FPaths::Combine(LoreRoot.Path, TEXT("/Engine/Programs/SubmitTool/Config/Lore/{TYPE}.ini")),
		FPaths::Combine(LoreRoot.Path, TEXT("/Engine/Programs/SubmitTool/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini")),
		FPaths::Combine(LoreRoot.Path, TEXT("/Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config/Lore/{TYPE}.ini")),
		FPaths::Combine(LoreRoot.Path, TEXT("/Engine/Restricted/NotForLicensees/Programs/SubmitTool/Config/Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini")),
	};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		CHECK_EQUALS(TEXT("Lore layer path"), FString(Hierarchy[Index].Path), ExpectedPaths[Index]);
	}

	// Base layers are absolute and must not be rewritten by the restricted-location expansion.
	CHECK(EnumHasAnyFlags(Hierarchy[0].Flag, EConfigLayerFlags::NoExpand));
	CHECK(EnumHasAnyFlags(Hierarchy[2].Flag, EConfigLayerFlags::NoExpand));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::Workspace::Root dir with a trailing separator", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	FScratchRoot Root;
	Root.AddMarker(TEXT(".lore"));
	CHECK(FLoreWorkspace::IsLoreWorkspace(Root.Path + TEXT("/")));
}

GROUP_TEST_CASE("LoreSeam", "SubmitTool::Lore::CommandLine::Headless flags stay valid in Lore mode", "[SubmitTool][Lore]")
{
	using namespace LoreSeamTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".urc"));

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -auto-submit -accept-failed=Tag,E2EOptional -events-file=%s/events.ndjson -ini-file=%s/fixture.ini"),
		*LoreRoot.Path, *LoreRoot.Path, *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().IsLoreMode());
	CHECK(FCmdLineParameters::Get().ValidateParameters());

	FCommandLine::Set(*FString::Printf(TEXT("-root-dir=\"%s\" -validate -revision %s -events-file=%s/events.ndjson"), *LoreRoot.Path, LoreRevisionHash, *LoreRoot.Path));
	CHECK(FCmdLineParameters::Get().ValidateParameters());
}

#endif // WITH_LOW_LEVEL_TESTS
