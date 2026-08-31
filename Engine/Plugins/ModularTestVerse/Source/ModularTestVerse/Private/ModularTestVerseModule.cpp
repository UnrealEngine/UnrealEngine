// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if WITH_MODULAR_TEST_RUNNER

#include "IModularTestDiscoveryProvider.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "SolarisLoadCompilerModule.h"
#include "ModularTestLog.h"
#include "Containers/Ticker.h"
#include "E2E/MTFWaitHeartbeat.h"
#include "HAL/PlatformTime.h"
#include "MTFTimeoutTypes.h"

class AUTORTFM_DISABLE FVerseTestDiscoveryProvider : public IModularTestDiscoveryProvider
{
public:
	void OnTestCompanionsMounted(const TArray<FString>& MountedTestCompanionNames, TFunction<void()> OnComplete) override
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
			OnComplete();
			return;
		}

		if (!ISolarisLoadCompilerModule::IsLoaded())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] SolarisLoadCompiler not loaded - cannot compile Verse tests");
			OnComplete();
			return;
		}

		WaitForDeferredPluginsToDrainThenCompile(MoveTemp(OnComplete));
	}

	void DiscoverTests(const FString& TestCompanionName, const FString& PluginUnderTestName) override
	{
		// Verse-compiled test classes are UModularTest subclasses registered in the UObject
		// hierarchy after Solaris compilation. The built-in content discovery path finds
		// them naturally via GetDerivedClassNames in the Asset Registry.
	}

private:
	// A synchronous wait here would hold the game thread hostage while Solaris drains its
	// deferred-plugin queue on that same thread, so the queue could never drain. Re-checking
	// from a fresh ticker registration each frame lets boot keep progressing between checks.
	static void WaitForDeferredPluginsToDrainThenCompile(TFunction<void()> OnComplete)
	{
		static constexpr double DeferredPluginDrainBaseTimeoutSeconds = 300.0;

		const double DeferredPluginDrainTimeoutSeconds = DeferredPluginDrainBaseTimeoutSeconds * UE::MTF::GetEffectiveTimeoutScale();
		const double StartTime = FPlatformTime::Seconds();

		UE_LOGF(LogModularTest, Warning, "[VerseDiscovery] DIAGNOSTIC entry: HaveAllModuleLoadingPhasesCompleted=%d IsVerseBuildCurrentlyDeferred=%d",
			ISolarisModule::Get().HaveAllModuleLoadingPhasesCompleted() ? 1 : 0,
			ISolarisModule::Get().IsVerseBuildCurrentlyDeferred() ? 1 : 0);

		if (!ISolarisModule::Get().IsVerseBuildCurrentlyDeferred())
		{
			CompileAndDiscover(MoveTemp(OnComplete));
			return;
		}

		FMTFWaitHeartbeat WaitHeartbeat(TEXT("VerseDeferredPluginDrain"), DeferredPluginDrainTimeoutSeconds, StartTime);

		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[StartTime, DeferredPluginDrainTimeoutSeconds, WaitHeartbeat, OnComplete = MoveTemp(OnComplete)](float DeltaSeconds) mutable
			{
				if (!ISolarisModule::Get().IsVerseBuildCurrentlyDeferred())
				{
					CompileAndDiscover(MoveTemp(OnComplete));
					return false;
				}

				const double ElapsedSeconds = FPlatformTime::Seconds() - StartTime;

				if (!UE::MTF::AreTimeoutsSuppressed() && ElapsedSeconds > DeferredPluginDrainTimeoutSeconds)
				{
					UE_LOGF(LogModularTest, Warning, "[VerseDiscovery] DIAGNOSTIC timeout: HaveAllModuleLoadingPhasesCompleted=%d IsVerseBuildCurrentlyDeferred=%d",
						ISolarisModule::Get().HaveAllModuleLoadingPhasesCompleted() ? 1 : 0,
						ISolarisModule::Get().IsVerseBuildCurrentlyDeferred() ? 1 : 0);
					UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Timed out waiting for mounted test companion plugins to leave Solaris' deferred queue; proceeding with a build anyway, results may be incomplete");
					CompileAndDiscover(MoveTemp(OnComplete));
					return false;
				}

				WaitHeartbeat.Tick(FPlatformTime::Seconds());
				return true;
			}), 0.0f);
	}

	static void CompileAndDiscover(TFunction<void()> OnComplete)
	{
		UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Compiling Verse content...");
		TFuture<TSharedRef<FSolBuildResults>> Future = ISolarisLoadCompilerModule::Get().RequestRebuild();
		if (!Future.IsValid())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] RequestRebuild returned no future - a build barrier is likely active");
			OnComplete();
			return;
		}

		TSharedRef<FSolBuildResults> Results = Future.Get();

		if (Results->HasBuildFailures())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Verse compilation failed");
			OnComplete();
			return;
		}

		UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Verse compilation succeeded");
		OnComplete();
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
