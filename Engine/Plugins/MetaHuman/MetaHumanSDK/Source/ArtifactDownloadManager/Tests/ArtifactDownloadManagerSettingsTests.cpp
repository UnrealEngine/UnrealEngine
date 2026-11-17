// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerLimitsTestAccess.h"
#include "ArtifactDownloadManagerSettings.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

namespace UE::ArtifactDownloadManager::Tests
{
/** Changes one host key in the Editor ini for a test, then puts the old state back. */
class FScopedHostKey
{
public:
	explicit FScopedHostKey(const TCHAR* InKey)
	    : Key(InKey)
	{
		bHadValue = GConfig->GetString(UArtifactDownloadManagerSettings::HostsSection, Key, OldValue, GEditorIni);
	}

	~FScopedHostKey()
	{
		if (bHadValue)
		{
			Set(*OldValue);
		}
		else
		{
			Remove();
		}
	}

	void Set(const TCHAR* Value) const
	{
		GConfig->SetString(UArtifactDownloadManagerSettings::HostsSection, Key, Value, GEditorIni);
	}

	void Remove() const
	{
		GConfig->RemoveKey(UArtifactDownloadManagerSettings::HostsSection, Key, GEditorIni);
	}

	bool HadValue() const
	{
		return bHadValue;
	}

private:
	const TCHAR* Key;
	FString OldValue;
	bool bHadValue = false;
};
} // namespace UE::ArtifactDownloadManager::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsLimitsInRangeTest,
    "ArtifactDownloadManager.Settings.LimitsInRange",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsLimitsInRangeTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanSDK"));
	if (!TestTrue(TEXT("MetaHumanSDK plugin found"), Plugin.IsValid()))
	{
		return false;
	}

	const FString IniPath = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Config"), TEXT("DefaultMetaHumanSDK.ini"));
	FConfigFile Ini;
	Ini.Read(IniPath);

	const TCHAR* Section = TEXT("/Script/ArtifactDownloadManager.ArtifactDownloadManagerLimits");
	if (!TestNotNull(TEXT("Limits section in the ini"), Ini.FindSection(Section)))
	{
		return false;
	}

	using FLimits = UArtifactDownloadManagerLimits;
	using FLimitsAccess = FArtifactDownloadManagerLimitsTestAccess;
	FLimits* Loaded = GetMutableDefault<FLimits>();

	// Every key must be in the plugin ini, and in range there and in the merged config.
	const FString& ConfigName = Loaded->GetClass()->GetConfigName();

	auto CheckFloat = [this, &Ini, Section, &ConfigName](const TCHAR* Key, const float Min, const float Max, const float LoadedValue)
	{
		float IniValue = 0.f;
		if (TestTrue(*FString::Printf(TEXT("%s in the plugin ini"), Key), Ini.GetFloat(Section, Key, IniValue)))
		{
			TestTrue(*FString::Printf(TEXT("%s is %g in the plugin ini, allowed %g to %g"), Key, IniValue, Min, Max), IniValue >= Min && IniValue <= Max);
		}
		float EffectiveValue = 0.f;
		if (TestTrue(*FString::Printf(TEXT("%s in the config"), Key), GConfig->GetFloat(Section, Key, EffectiveValue, ConfigName)))
		{
			TestTrue(
			    *FString::Printf(TEXT("%s is %g in the config, allowed %g to %g"), Key, EffectiveValue, Min, Max),
			    EffectiveValue >= Min && EffectiveValue <= Max
			);
			TestEqual(*FString::Printf(TEXT("%s loaded value matches the config"), Key), LoadedValue, EffectiveValue);
		}
	};

	auto CheckInt = [this, &Ini, Section, &ConfigName](const TCHAR* Key, const int32 Min, const int32 Max, const int32 LoadedValue)
	{
		int32 IniValue = 0;
		if (TestTrue(*FString::Printf(TEXT("%s in the plugin ini"), Key), Ini.GetInt(Section, Key, IniValue)))
		{
			TestTrue(*FString::Printf(TEXT("%s is %d in the plugin ini, allowed %d to %d"), Key, IniValue, Min, Max), IniValue >= Min && IniValue <= Max);
		}
		int32 EffectiveValue = 0;
		if (TestTrue(*FString::Printf(TEXT("%s in the config"), Key), GConfig->GetInt(Section, Key, EffectiveValue, ConfigName)))
		{
			TestTrue(
			    *FString::Printf(TEXT("%s is %d in the config, allowed %d to %d"), Key, EffectiveValue, Min, Max),
			    EffectiveValue >= Min && EffectiveValue <= Max
			);
			TestEqual(*FString::Printf(TEXT("%s loaded value matches the config"), Key), LoadedValue, EffectiveValue);
		}
	};

	CheckFloat(
	    TEXT("ActivityTimeoutSeconds"), FLimits::MinActivityTimeoutSeconds, FLimits::MaxActivityTimeoutSeconds, FLimitsAccess::ActivityTimeoutSeconds(*Loaded)
	);
	CheckFloat(
	    TEXT("ServiceCallTimeoutSeconds"),
	    FLimits::MinServiceCallTimeoutSeconds,
	    FLimits::MaxServiceCallTimeoutSeconds,
	    FLimitsAccess::ServiceCallTimeoutSeconds(*Loaded)
	);
	CheckInt(TEXT("ServiceCallRetries"), FLimits::MinServiceCallRetries, FLimits::MaxServiceCallRetries, FLimitsAccess::ServiceCallRetries(*Loaded));
	CheckInt(
	    TEXT("AttemptsWithoutProgress"),
	    FLimits::MinAttemptsWithoutProgress,
	    FLimits::MaxAttemptsWithoutProgress,
	    FLimitsAccess::AttemptsWithoutProgress(*Loaded)
	);
	CheckFloat(
	    TEXT("SecondsWithoutProgress"), FLimits::MinSecondsWithoutProgress, FLimits::MaxSecondsWithoutProgress, FLimitsAccess::SecondsWithoutProgress(*Loaded)
	);
	CheckFloat(TEXT("BackoffFirstSeconds"), FLimits::MinBackoffFirstSeconds, FLimits::MaxBackoffFirstSeconds, FLimitsAccess::BackoffFirstSeconds(*Loaded));
	CheckFloat(TEXT("BackoffMaxSeconds"), FLimits::MinBackoffMaxSeconds, FLimits::MaxBackoffMaxSeconds, FLimitsAccess::BackoffMaxSeconds(*Loaded));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsServiceDefaultsTest,
    "ArtifactDownloadManager.Settings.ServiceDefaults",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsServiceDefaultsTest::RunTest(const FString& Parameters)
{
	const UClass* SettingsClass = UArtifactDownloadManagerSettings::StaticClass();
	// Editor saves must only reach the user's own ini, never a shared project or plugin ini.
	TestFalse(TEXT("Settings save to the user's ini only"), SettingsClass->HasAnyClassFlags(CLASS_DefaultConfig));
	TestEqual(TEXT("Settings use the user's ini"), SettingsClass->ClassConfigName, FName(TEXT("EditorPerProjectUserSettings")));

	const UArtifactDownloadManagerSettings* Settings = GetDefault<UArtifactDownloadManagerSettings>();
	FString Override;
	if (GConfig->GetString(*SettingsClass->GetPathName(), TEXT("Environment"), Override, SettingsClass->GetConfigName()))
	{
		AddInfo(FString::Printf(TEXT("Environment is set in the ini to %s, default not checked."), *Override));
	}
	else
	{
		TestEqual(TEXT("Environment default"), Settings->Environment, EArtifactServiceEnvironment::Production);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsServiceUrlTest,
    "ArtifactDownloadManager.Settings.ServiceUrl",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsServiceUrlTest::RunTest(const FString& Parameters)
{
	UArtifactDownloadManagerSettings* Settings = NewObject<UArtifactDownloadManagerSettings>(GetTransientPackage());
	const FString ProductionUrl = UArtifactDownloadManagerSettings::ProductionUrl;

	// A custom URL must not change the built-in environments.
	Settings->CustomUrl = TEXT("https://custom.example.com/");

	Settings->Environment = EArtifactServiceEnvironment::Production;
	FString Url;
	TestTrue(TEXT("Production URL is usable"), Settings->GetServiceUrl(Url));
	TestEqual(TEXT("Production URL"), Url, ProductionUrl);

	Settings->Environment = EArtifactServiceEnvironment::CustomUrl;
	TestTrue(TEXT("Custom URL is usable"), Settings->GetServiceUrl(Url));
	TestEqual(TEXT("Custom URL"), Url, FString(TEXT("https://custom.example.com")));

	Settings->CustomUrl = TEXT("https://localhost:8443/api");
	TestTrue(TEXT("Custom URL with a port is usable"), Settings->GetServiceUrl(Url));
	Settings->CustomUrl = TEXT("https://[::1]:8443");
	TestTrue(TEXT("Custom IPv6 URL with a port is usable"), Settings->GetServiceUrl(Url));
	Settings->CustomUrl = TEXT("https://[::1]");
	TestTrue(TEXT("Custom IPv6 URL is usable"), Settings->GetServiceUrl(Url));
	Settings->CustomUrl = TEXT("https://custom.example.com:65535");
	TestTrue(TEXT("Highest port is usable"), Settings->GetServiceUrl(Url));

	const TCHAR* Refused[] = { TEXT(""),
		                       TEXT("http://custom.example.com"),
		                       TEXT("https://"),
		                       TEXT("custom.example.com"),
		                       TEXT("https://?x"),
		                       TEXT("https:///api"),
		                       TEXT("https://:443"),
		                       TEXT("https://user@"),
		                       TEXT("https://user:pass@custom.example.com"),
		                       TEXT("https://custom.example.com?token=x"),
		                       TEXT("https://custom.example.com#x"),
		                       TEXT("https://custom.example.com:bad"),
		                       TEXT("https://custom.example.com:"),
		                       TEXT("https://custom.example.com:65536"),
		                       TEXT("https://custom.example.com:70000"),
		                       TEXT("https://custom.example.com:0"),
		                       TEXT("https://a:b]"),
		                       TEXT("https://custom example.com"),
		                       TEXT("https://a:b:443"),
		                       TEXT("https://[::1"),
		                       TEXT("https://["),
		                       TEXT("https://[]"),
		                       TEXT("https://host:\u0664\u0664\u0663") };
	AddExpectedError(TEXT("must start with https://"), EAutomationExpectedErrorFlags::Contains, UE_ARRAY_COUNT(Refused));
	for (const TCHAR* Bad : Refused)
	{
		Settings->CustomUrl = Bad;
		TestFalse(*FString::Printf(TEXT("\"%s\" is refused"), Bad), Settings->GetServiceUrl(Url));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsInternalHostsTest,
    "ArtifactDownloadManager.Settings.InternalHosts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsInternalHostsTest::RunTest(const FString& Parameters)
{
	using UE::ArtifactDownloadManager::Tests::FScopedHostKey;

	UArtifactDownloadManagerSettings* Settings = NewObject<UArtifactDownloadManagerSettings>(GetTransientPackage());
	const FString ProductionUrl = UArtifactDownloadManagerSettings::ProductionUrl;
	FString Url;

	auto CheckHost = [this, Settings, &ProductionUrl, &Url](const EArtifactServiceEnvironment Environment, const TCHAR* Key)
	{
		const FScopedHostKey HostKey(Key);
		Settings->Environment = Environment;

		// Only internal machines have the restricted ini.
		if (HostKey.HadValue())
		{
			TestTrue(*FString::Printf(TEXT("%s host from the ini is usable"), Key), Settings->GetServiceUrl(Url));
			TestNotEqual(*FString::Printf(TEXT("%s host from the ini is not production"), Key), Url, ProductionUrl);
		}

		HostKey.Set(TEXT(" https://internal.example.com/ "));
		TestTrue(*FString::Printf(TEXT("%s host is usable"), Key), Settings->GetServiceUrl(Url));
		TestEqual(*FString::Printf(TEXT("%s host is trimmed"), Key), Url, FString(TEXT("https://internal.example.com")));

		AddExpectedError(FString::Printf(TEXT("Service '%s' has a bad URL in the Editor ini."), Key), EAutomationExpectedErrorFlags::Contains, 2);
		HostKey.Set(TEXT("http://internal.example.com"));
		TestFalse(*FString::Printf(TEXT("%s host without https is refused"), Key), Settings->GetServiceUrl(Url));
		HostKey.Set(TEXT("https://internal.example.com?x=1"));
		TestFalse(*FString::Printf(TEXT("%s host with a query is refused"), Key), Settings->GetServiceUrl(Url));
		TestTrue(*FString::Printf(TEXT("%s gives no URL when refused"), Key), Url.IsEmpty());

		AddExpectedError(FString::Printf(TEXT("Service '%s' is not available in this build."), Key), EAutomationExpectedErrorFlags::Contains, 1);
		HostKey.Remove();
		TestFalse(*FString::Printf(TEXT("%s without a key is refused"), Key), Settings->GetServiceUrl(Url));
		TestTrue(*FString::Printf(TEXT("%s gives no URL without a key"), Key), Url.IsEmpty());
	};
	CheckHost(EArtifactServiceEnvironment::Gamedev, TEXT("Gamedev"));
	CheckHost(EArtifactServiceEnvironment::CI, TEXT("CI"));

	// Production never comes from the ini.
	const FScopedHostKey ProductionKey(TEXT("Production"));
	ProductionKey.Set(TEXT("https://other.example.com"));
	Settings->Environment = EArtifactServiceEnvironment::Production;
	TestTrue(TEXT("Production URL is usable"), Settings->GetServiceUrl(Url));
	TestEqual(TEXT("Production URL ignores the ini"), Url, ProductionUrl);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsSetEnvironmentTest,
    "ArtifactDownloadManager.Settings.SetEnvironment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsSetEnvironmentTest::RunTest(const FString& Parameters)
{
	UArtifactDownloadManagerSettings* Settings = NewObject<UArtifactDownloadManagerSettings>(GetTransientPackage());
	Settings->CustomUrl = TEXT("https://kept.example.com");

	TestTrue(TEXT("gamedev is accepted"), Settings->SetEnvironmentFromArgs({ TEXT("gamedev") }));
	TestEqual(TEXT("gamedev is set"), Settings->Environment, EArtifactServiceEnvironment::Gamedev);
	TestTrue(TEXT("ci is accepted"), Settings->SetEnvironmentFromArgs({ TEXT("ci") }));
	TestEqual(TEXT("ci is set"), Settings->Environment, EArtifactServiceEnvironment::CI);
	TestTrue(TEXT("prod is accepted"), Settings->SetEnvironmentFromArgs({ TEXT("prod") }));
	TestEqual(TEXT("prod is set"), Settings->Environment, EArtifactServiceEnvironment::Production);

	TestTrue(TEXT("custom is accepted"), Settings->SetEnvironmentFromArgs({ TEXT("custom") }));
	TestEqual(TEXT("custom is set"), Settings->Environment, EArtifactServiceEnvironment::CustomUrl);
	TestEqual(TEXT("custom alone keeps the URL"), Settings->CustomUrl, FString(TEXT("https://kept.example.com")));
	TestTrue(TEXT("custom with a URL is accepted"), Settings->SetEnvironmentFromArgs({ TEXT("custom"), TEXT("https://new.example.com") }));
	TestEqual(TEXT("custom with a URL sets it"), Settings->CustomUrl, FString(TEXT("https://new.example.com")));

	Settings->Environment = EArtifactServiceEnvironment::CI;
	AddExpectedError(TEXT("Unknown environment. Use prod, gamedev, ci or custom."), EAutomationExpectedErrorFlags::Contains, 2);
	TestFalse(TEXT("No argument is refused"), Settings->SetEnvironmentFromArgs({}));
	TestFalse(TEXT("A URL as the name is refused"), Settings->SetEnvironmentFromArgs({ TEXT("https://user:pass@example.com") }));

	AddExpectedError(TEXT("Too many arguments. Only custom takes a URL."), EAutomationExpectedErrorFlags::Contains, 2);
	TestFalse(TEXT("A URL after gamedev is refused"), Settings->SetEnvironmentFromArgs({ TEXT("gamedev"), TEXT("https://x.example.com") }));
	TestFalse(TEXT("Two URLs are refused"), Settings->SetEnvironmentFromArgs({ TEXT("custom"), TEXT("https://a.example.com"), TEXT("b") }));

	TestEqual(TEXT("A refused command keeps the environment"), Settings->Environment, EArtifactServiceEnvironment::CI);
	TestEqual(TEXT("A refused command keeps the URL"), Settings->CustomUrl, FString(TEXT("https://new.example.com")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerSettingsPageTest, "ArtifactDownloadManager.Settings.Page", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerSettingsPageTest::RunTest(const FString& Parameters)
{
	const UArtifactDownloadManagerSettings* Settings = GetDefault<UArtifactDownloadManagerSettings>();
	TestFalse(TEXT("The page is not listed by default"), Settings->SupportsAutoRegistration());

	IConsoleVariable* ShowSettings = IConsoleManager::Get().FindConsoleVariable(TEXT("ArtifactDownloadManager.ShowSettings"));
	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	if (!TestNotNull(TEXT("ShowSettings variable"), ShowSettings) || !TestNotNull(TEXT("Settings module"), SettingsModule))
	{
		return false;
	}

	auto HasPage = [SettingsModule, Settings]()
	{
		const TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(Settings->GetContainerName());
		const TSharedPtr<ISettingsCategory> Category = Container.IsValid() ? Container->GetCategory(Settings->GetCategoryName()) : nullptr;
		return Category.IsValid() && Category->GetSection(Settings->GetSectionName(), true).IsValid();
	};

	const bool bWasShown = ShowSettings->GetBool();
	ShowSettings->Set(false, ECVF_SetByConsole);
	TestFalse(TEXT("The page is hidden when the variable is off"), HasPage());
	ShowSettings->Set(true, ECVF_SetByConsole);
	TestTrue(TEXT("The page is shown when the variable is on"), HasPage());
	ShowSettings->Set(bWasShown, ECVF_SetByConsole);
	TestEqual(TEXT("The page is back as it was"), HasPage(), bWasShown);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
