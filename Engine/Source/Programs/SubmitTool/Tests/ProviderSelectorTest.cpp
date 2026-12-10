// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers the provider decision for every launch shape: -provider, Perforce arguments on a root that also
// holds a Lore marker (a Perforce workspace synced through Lore), the marker alone, and the default; and
// that the command line rules, IsLoreMode and the Lore config layers follow the same decision.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "CommandLine/CmdLineParameters.h"
#include "CommandLine/SubmitToolProviderSelector.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreWorkspace.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace ProviderSelectorTestHelpers
{
	struct FScratchRoot
	{
		FScratchRoot()
			: Path(FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("SubmitToolProviderSelectorTest"), FGuid::NewGuid().ToString()))
		{
			FPaths::NormalizeDirectoryName(Path);
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FScratchRoot()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}

		void AddMarker(const TCHAR* InMarkerDir) const
		{
			FFileHelper::SaveStringToFile(TEXT("# test marker\n"), *FPaths::Combine(Path, InMarkerDir, TEXT("config.toml")));
		}

		FString Path;
	};

	// Clears the environment the selector reads for the scope, so a machine's P4 settings do not change the rows.
	struct FCleanProviderEnvironment
	{
		FCleanProviderEnvironment()
		{
			for (const TCHAR* Name : Names)
			{
				Saved.Add(FPlatformMisc::GetEnvironmentVariable(Name));
				FPlatformMisc::SetEnvironmentVar(Name, TEXT(""));
			}
		}
		~FCleanProviderEnvironment()
		{
			for (int32 Index = 0; Index < Saved.Num(); ++Index)
			{
				FPlatformMisc::SetEnvironmentVar(Names[Index], *Saved[Index]);
			}
		}
		static constexpr const TCHAR* Names[] = { TEXT("P4PORT"), TEXT("P4CLIENT"), TEXT("P4CONFIG"), TEXT("SUBMITTOOL_DISABLE_LORE") };
		TArray<FString> Saved;
	};

	struct FRow
	{
		const TCHAR* Name;
		const TCHAR* Provider;
		bool bCl;
		bool bP4Args;
		bool bMarker;
		ESubmitToolProvider Expected;
		ESubmitToolProviderReason ExpectedReason;
		bool bParameterError;
		bool bSessionError;
	};
}

GROUP_AFTER_ALL("ProviderSelector")
{
	FCommandLine::Set(TEXT(""));
}

GROUP_TEST_CASE("ProviderSelector", "SubmitTool::Provider::Decision table", "[SubmitTool][Lore]")
{
	using namespace ProviderSelectorTestHelpers;
	using P = ESubmitToolProvider;
	using R = ESubmitToolProviderReason;
	const FRow Rows[] =
	{
		{ TEXT("nothing"),                          nullptr,       false, false, false, P::Perforce, R::Default,    false, false },
		{ TEXT("marker only"),                      nullptr,       false, false, true,  P::Lore,     R::LoreMarker, false, false },
		{ TEXT("marker + p4 args + cl (hybrid)"),   nullptr,       true,  true,  true,  P::Perforce, R::P4Args,     false, false },
		{ TEXT("marker + cl only"),                 nullptr,       true,  false, true,  P::Perforce, R::P4Args,     false, false },
		{ TEXT("marker + p4 args only"),            nullptr,       false, true,  true,  P::Perforce, R::P4Args,     false, false },
		{ TEXT("p4 args, no marker"),               nullptr,       true,  true,  false, P::Perforce, R::P4Args,     false, false },
		{ TEXT("lore over p4 args and cl"),         TEXT("lore"),  true,  true,  true,  P::Lore,     R::Explicit,   false, false },
		{ TEXT("LoRe case-insensitive"),            TEXT("LoRe"),  false, false, true,  P::Lore,     R::Explicit,   false, false },
		{ TEXT("perforce over marker"),             TEXT("perforce"), false, false, true, P::Perforce, R::Explicit, false, false },
		{ TEXT("PERFORCE, no marker"),              TEXT("PERFORCE"), false, false, false, P::Perforce, R::Explicit, false, false },
		{ TEXT("lore without marker"),              TEXT("lore"),  false, false, false, P::Lore,     R::Explicit,   false, true },
		{ TEXT("invalid value, marker"),            TEXT("git"),   false, false, true,  P::Lore,     R::LoreMarker, true,  false },
		{ TEXT("invalid value, p4 args"),           TEXT("p4"),    false, true,  true,  P::Perforce, R::P4Args,     true,  false },
		{ TEXT("empty value"),                      TEXT(""),      false, false, false, P::Perforce, R::Default,    true,  false },
	};
	for (const FRow& Row : Rows)
	{
		FSubmitToolProviderInputs Inputs;
		Inputs.bHasProvider = Row.Provider != nullptr;
		Inputs.ProviderValue = Row.Provider != nullptr ? Row.Provider : TEXT("");
		Inputs.bHasChangelist = Row.bCl;
		Inputs.bHasPerforceConnectionArgs = Row.bP4Args;
		Inputs.bRootHasLoreMarker = Row.bMarker;
		Inputs.RootDir = TEXT("/ws");
		const FSubmitToolProviderSelection Selection = FSubmitToolProviderSelector::Select(Inputs);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: provider"), Row.Name), Selection.Provider == Row.Expected, true);
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("%s: reason"), Row.Name), FString(FSubmitToolProviderSelector::GetReasonName(Selection.Reason)), FString(FSubmitToolProviderSelector::GetReasonName(Row.ExpectedReason)));
		CHECK_EQUALS(*FString::Printf(TEXT("%s: parameter error"), Row.Name), !Selection.ParameterError.IsEmpty(), Row.bParameterError);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: session error"), Row.Name), !Selection.SessionError.IsEmpty(), Row.bSessionError);
	}

	FSubmitToolProviderInputs NoMarker;
	NoMarker.bHasProvider = true;
	NoMarker.ProviderValue = TEXT("lore");
	NoMarker.RootDir = TEXT("/not/a/lore/root");
	const FString SessionError = FSubmitToolProviderSelector::Select(NoMarker).SessionError;
	CHECK(SessionError.Contains(TEXT("/not/a/lore/root")));
	CHECK(SessionError.Contains(TEXT(".lore/config.toml")));

	CHECK_EQUALS_SENSITIVE(TEXT("reason names"), FString(FSubmitToolProviderSelector::GetReasonName(R::P4Args)), FString(TEXT("p4-args")));
	CHECK_EQUALS_SENSITIVE(TEXT("reason names"), FString(FSubmitToolProviderSelector::GetReasonName(R::LoreMarker)), FString(TEXT("lore-marker")));
	CHECK_EQUALS_SENSITIVE(TEXT("reason names"), FString(FSubmitToolProviderSelector::GetReasonName(R::Explicit)), FString(TEXT("explicit")));
	CHECK_EQUALS_SENSITIVE(TEXT("reason names"), FString(FSubmitToolProviderSelector::GetReasonName(R::Default)), FString(TEXT("default")));
}

GROUP_TEST_CASE("ProviderSelector", "SubmitTool::Provider::Command line, IsLoreMode and config layers agree", "[SubmitTool][Lore]")
{
	using namespace ProviderSelectorTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	const FCleanProviderEnvironment CleanEnvironment;
	FScratchRoot LoreRoot;
	LoreRoot.AddMarker(TEXT(".lore"));
	FScratchRoot UrcRoot;
	UrcRoot.AddMarker(TEXT(".urc"));
	FScratchRoot PlainRoot;

	struct FCase
	{
		FString CommandLine;
		bool bLore;
		const TCHAR* Reason;
		bool bValid;
	};
	const FCase Cases[] =
	{
		{ FString::Printf(TEXT("-root-dir=%s"), *LoreRoot.Path), true, TEXT("lore-marker"), true },
		{ FString::Printf(TEXT("-root-dir=%s"), *UrcRoot.Path), true, TEXT("lore-marker"), true },
		// P4V / editor / UGS launch on a Perforce workspace synced through Lore.
		{ FString::Printf(TEXT("-server x:1666 -client y -user z -cl 1 -root-dir=%s"), *LoreRoot.Path), false, TEXT("p4-args"), true },
		{ FString::Printf(TEXT("-server=x:1666 -client=y -user=z -root-dir=%s"), *LoreRoot.Path), false, TEXT("p4-args"), true },
		{ FString::Printf(TEXT("-cl 1 -root-dir=%s"), *LoreRoot.Path), false, TEXT("p4-args"), false },
		{ FString::Printf(TEXT("-cl=default -root-dir=%s"), *LoreRoot.Path), false, TEXT("p4-args"), false },
		{ FString::Printf(TEXT("-provider lore -root-dir=%s"), *LoreRoot.Path), true, TEXT("explicit"), true },
		{ FString::Printf(TEXT("-provider=Lore -server x:1666 -client y -user z -root-dir=%s"), *LoreRoot.Path), true, TEXT("explicit"), true },
		{ FString::Printf(TEXT("-provider perforce -server x:1666 -client y -user z -root-dir=%s"), *LoreRoot.Path), false, TEXT("explicit"), true },
		{ FString::Printf(TEXT("-provider perforce -root-dir=%s"), *LoreRoot.Path), false, TEXT("explicit"), false },
		{ FString::Printf(TEXT("-provider svn -root-dir=%s"), *LoreRoot.Path), true, TEXT("lore-marker"), false },
		{ FString::Printf(TEXT("-provider -root-dir=%s"), *LoreRoot.Path), true, TEXT("lore-marker"), false },
		{ FString::Printf(TEXT("-root-dir=%s"), *PlainRoot.Path), false, TEXT("default"), false },
		{ FString::Printf(TEXT("-server x:1666 -client y -user z -root-dir=%s"), *PlainRoot.Path), false, TEXT("p4-args"), true },
		// A session error, not a command line error: reported when the session starts.
		{ FString::Printf(TEXT("-provider lore -root-dir=%s"), *PlainRoot.Path), true, TEXT("explicit"), true },
		{ FString::Printf(TEXT("-root-dir=%s -revision 789849"), *LoreRoot.Path), true, TEXT("lore-marker"), true },
		{ FString::Printf(TEXT("-server x:1666 -client y -user z -root-dir=%s -revision 789849"), *LoreRoot.Path), false, TEXT("p4-args"), false },
		{ FString::Printf(TEXT("-root-dir=%s -create-review"), *LoreRoot.Path), true, TEXT("lore-marker"), true },
		{ FString::Printf(TEXT("-server x:1666 -client y -user z -cl 1 -root-dir=%s -create-review"), *LoreRoot.Path), false, TEXT("p4-args"), false },
	};
	for (const FCase& Case : Cases)
	{
		FCommandLine::Set(*Case.CommandLine);
		const FSubmitToolProviderSelection Selection = FCmdLineParameters::Get().GetProviderSelection();
		CHECK_EQUALS(*FString::Printf(TEXT("%s: lore"), *Case.CommandLine), Selection.IsLore(), Case.bLore);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: IsLoreMode agrees"), *Case.CommandLine), FCmdLineParameters::Get().IsLoreMode(), Case.bLore);
		CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("%s: reason"), *Case.CommandLine), FString(FSubmitToolProviderSelector::GetReasonName(Selection.Reason)), FString(Case.Reason));
		CHECK_EQUALS(*FString::Printf(TEXT("%s: valid"), *Case.CommandLine), FCmdLineParameters::Get().ValidateParameters(), Case.bValid);

		TArray<FConfigLayer> Layers;
		FLoreWorkspace::AppendConfigLayers(Layers);
		CHECK_EQUALS(*FString::Printf(TEXT("%s: Lore config layers"), *Case.CommandLine), Layers.Num(), Case.bLore ? 2 : 0);
	}
}

#endif // WITH_LOW_LEVEL_TESTS
