// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestEnvFingerprint.h"

#if WITH_MODULAR_TEST_RUNNER

#include "HAL/PlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "ModularTestLog.h"
#include "Templates/TypeHash.h"

namespace UE::MTF
{

static FString TruncateValueForLog(const FString& Value)
{
	static constexpr int32 MaxValueChars = 200;

	if (Value.Len() <= MaxValueChars)
	{
		return Value;
	}

	return Value.Left(MaxValueChars) + TEXT("...");
}

static bool ShouldReportSection(const FString& SectionName, TConstArrayView<FString> WatchedSections)
{
	if (SectionName.EndsWith(TEXT("DeveloperSettings")))
	{
		return true;
	}

	return WatchedSections.Contains(SectionName);
}

TArray<FString> BuildConfigFingerprintLines(const FConfigFile& UserConfig, TConstArrayView<FString> WatchedSections)
{
	TArray<FString> Lines;

	for (const TPair<FString, FConfigSection>& Section : UserConfig)
	{
		if (!ShouldReportSection(Section.Key, WatchedSections))
		{
			continue;
		}

		for (const TPair<FName, FConfigValue>& Pair : Section.Value)
		{
			Lines.Add(FString::Printf(TEXT("[%s] %s=%s"), *Section.Key, *Pair.Key.ToString(), *TruncateValueForLog(Pair.Value.GetValue())));
		}
	}

	return Lines;
}

static TArray<FString> GetWatchedUserConfigSections()
{
	TArray<FString> Sections;
	Sections.Add(TEXT("/Script/UnrealEd.LevelEditorPlaySettings"));
	Sections.Add(TEXT("/Script/Engine.AutomationTestSettings"));
	Sections.Add(TEXT("/Script/ModularTestFramework.MTFTimeoutSettings"));
	Sections.Add(TEXT("ModularTest"));
	Sections.Add(TEXT("ConsoleVariables"));

	TArray<FString> Configured;
	if (GConfig != nullptr && GConfig->GetArray(TEXT("ModularTest"), TEXT("FingerprintUserConfigSections"), Configured, GEngineIni) > 0)
	{
		Sections.Append(Configured);
	}

	return Sections;
}

static void AppendUserConfigOverrideLines(const TCHAR* FileLabel, const FString& IniPath, TConstArrayView<FString> WatchedSections, TArray<FString>& OutLines)
{
	if (IniPath.IsEmpty() || !FPaths::FileExists(IniPath))
	{
		return;
	}

	FConfigFile UserConfig;
	UserConfig.Read(IniPath);

	for (const FString& Line : BuildConfigFingerprintLines(UserConfig, WatchedSections))
	{
		OutLines.Add(FString::Printf(TEXT("%s %s"), FileLabel, *Line));
	}
}

static void AppendStartupCVarOverrideLines(TArray<FString>& OutLines)
{
	const FString ConsoleVariablesPath = FPaths::Combine(FPaths::EngineDir(), TEXT("Config"), TEXT("ConsoleVariables.ini"));

	if (!FPaths::FileExists(ConsoleVariablesPath))
	{
		return;
	}

	FConfigFile CVarConfig;
	CVarConfig.Read(ConsoleVariablesPath);

	const FString PlatformName = FPlatformProperties::IniPlatformName();
	const FString SectionNames[] = { TEXT("Startup"), FString::Printf(TEXT("Startup_%s"), *PlatformName) };

	for (const FString& SectionName : SectionNames)
	{
		const FConfigSection* Section = CVarConfig.FindSection(SectionName);

		if (Section == nullptr)
		{
			continue;
		}

		for (const TPair<FName, FConfigValue>& Pair : *Section)
		{
			OutLines.Add(FString::Printf(TEXT("ConsoleVariables.ini [%s] %s=%s"), *SectionName, *Pair.Key.ToString(), *TruncateValueForLog(Pair.Value.GetValue())));
		}
	}
}

void LogEnvironmentFingerprint()
{
	const TArray<FString> WatchedSections = GetWatchedUserConfigSections();

	TArray<FString> OverrideLines;
	AppendUserConfigOverrideLines(TEXT("EditorPerProjectUserSettings"), GEditorPerProjectIni, WatchedSections, OverrideLines);
	AppendUserConfigOverrideLines(TEXT("Engine"), GEngineIni, WatchedSections, OverrideLines);
	AppendStartupCVarOverrideLines(OverrideLines);

	// Sorted so two runs' logs diff line-by-line and identical override sets digest identically regardless of file order.
	OverrideLines.Sort();

	for (const FString& Line : OverrideLines)
	{
		UE_LOGF(LogModularTest, Display, "[EnvFingerprint] %ls", *Line);
	}

	if (OverrideLines.IsEmpty())
	{
		UE_LOGF(LogModularTest, Display, "[EnvFingerprint] No machine-local overrides in watched user config sections or ConsoleVariables.ini");
	}

	uint32 Digest = 0;
	for (const FString& Line : OverrideLines)
	{
		Digest = HashCombine(Digest, FCrc::StrCrc32(*Line));
	}

	UE_LOGF(LogModularTest, Display, "[EnvFingerprint] Digest %08X (%d override lines)", Digest, OverrideLines.Num());
}

} // namespace UE::MTF

#endif // WITH_MODULAR_TEST_RUNNER
