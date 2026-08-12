// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if WITH_MODULAR_TEST_RUNNER

#include "IModularTestDiscoveryProvider.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IPluginManager.h"
#include "SolarisLoadCompilerModule.h"
#include "ModularTestLog.h"

class AUTORTFM_DISABLE FVerseTestDiscoveryProvider : public IModularTestDiscoveryProvider
{
public:
	void OnTestCompanionsMounted(const TArray<FString>& MountedTestCompanionNames) override
	{
		bool bHasVerseCompanions = false;
		IPluginManager& PM = IPluginManager::Get();
		for (const FString& Name : MountedTestCompanionNames)
		{
			TSharedPtr<IPlugin> Plugin = PM.FindPlugin(Name);
			if (Plugin.IsValid() && Plugin->CanContainVerse())
			{
				bHasVerseCompanions = true;
				break;
			}
		}

		if (!bHasVerseCompanions)
		{
			return;
		}

		if (!ISolarisLoadCompilerModule::IsLoaded())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] SolarisLoadCompiler not loaded - cannot compile Verse tests");
			return;
		}

		UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Compiling Verse content...");
		TFuture<TSharedRef<FSolBuildResults>> Future = ISolarisLoadCompilerModule::Get().RequestRebuild();
		TSharedRef<FSolBuildResults> Results = Future.Get();

		if (Results->HasBuildFailures())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Verse compilation failed");
			return;
		}

		UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Verse compilation succeeded");
	}

	void DiscoverTests(const FString& TestCompanionName, const FString& PluginUnderTestName) override
	{
		// Verse-compiled test classes are UModularTest subclasses registered in the UObject
		// hierarchy after Solaris compilation. The built-in content discovery path finds
		// them naturally via GetDerivedClassNames in the Asset Registry.
	}

};

class AUTORTFM_DISABLE FModularTestVerseModule : public IModuleInterface
{
public:
	void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(
			IModularTestDiscoveryProvider::FeatureName,
			&VerseProvider);
	}

	void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(
			IModularTestDiscoveryProvider::FeatureName,
			&VerseProvider);
	}

private:
	FVerseTestDiscoveryProvider VerseProvider;
};

IMPLEMENT_MODULE(FModularTestVerseModule, ModularTestVerse)

#else

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestVerse)

#endif // WITH_MODULAR_TEST_RUNNER
