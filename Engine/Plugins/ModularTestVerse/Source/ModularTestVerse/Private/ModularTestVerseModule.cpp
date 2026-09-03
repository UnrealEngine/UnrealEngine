// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#if WITH_MODULAR_TEST_RUNNER

#include "IModularTestDiscoveryProvider.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IPluginManager.h"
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

#if WITH_VERSE_COMPILER
		ScheduleVerseBuild(MoveTemp(OnComplete));
#else
		// The load compiler is a stub in this configuration and its ScheduleBuild never runs the callback.
		UE_LOGF(LogModularTest, Error, "[VerseDiscovery] No Verse compiler in this configuration - cannot compile Verse tests");
		OnComplete();
#endif // WITH_VERSE_COMPILER
	}

	void DiscoverTests(const FString& TestCompanionName, const FString& PluginUnderTestName) override
	{
		// Verse-compiled test classes are UModularTest subclasses registered in the UObject
		// hierarchy after Solaris compilation. The built-in content discovery path finds
		// them naturally via GetDerivedClassNames in the Asset Registry.
	}

private:
	struct FScheduledBuildOutcome
	{
		bool bCompleted = false;
		bool bHasFailures = false;
	};

	static void ScheduleVerseBuild(TFunction<void()> OnComplete)
	{
		ISolarisLoadCompilerModule& Compiler = ISolarisLoadCompilerModule::Get();

		// ScheduleBuild silently discards its callback while builds are denied, which would strand discovery.
		if (!Compiler.IsBuildingAllowed())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Verse builds are denied - cannot compile Verse tests");
			OnComplete();
			return;
		}

		UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Compiling Verse content...");

		// Heap state, not a stack local: a deferred build runs the callback long after this function returns.
		TSharedRef<FScheduledBuildOutcome> Outcome = MakeShared<FScheduledBuildOutcome>();

		// The callback only records the outcome, so the rest of discovery never runs on the build's own stack.
		Compiler.ScheduleBuild([Outcome](const TSharedRef<FSolBuildResults>& Results)
			{
				// HasBuildFailures alone misses a barrier-abort, which emits no diagnostics at all.
				Outcome->bHasFailures = Results->HasBuildFailures() || !Results->bSuccess;
				Outcome->bCompleted = true;
			});

		WaitForScheduledBuild(Outcome, MoveTemp(OnComplete));
	}

	static void WaitForScheduledBuild(const TSharedRef<FScheduledBuildOutcome>& Outcome, TFunction<void()> OnComplete)
	{
		static constexpr double ScheduledBuildBaseTimeoutSeconds = 300.0;

		const double ScheduledBuildTimeoutSeconds = ScheduledBuildBaseTimeoutSeconds * UE::MTF::GetEffectiveTimeoutScale();
		const double StartTime = FPlatformTime::Seconds();

		FMTFWaitHeartbeat WaitHeartbeat(TEXT("VerseScheduledBuild"), ScheduledBuildTimeoutSeconds, StartTime);

		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Outcome, StartTime, ScheduledBuildTimeoutSeconds, WaitHeartbeat, OnComplete = MoveTemp(OnComplete)](float DeltaSeconds) mutable
			{
				if (Outcome->bCompleted)
				{
					if (Outcome->bHasFailures)
					{
						UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Verse compilation failed");
					}
					else
					{
						UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Verse compilation succeeded");
					}

					OnComplete();
					return false;
				}

				const double ElapsedSeconds = FPlatformTime::Seconds() - StartTime;

				if (!UE::MTF::AreTimeoutsSuppressed() && ElapsedSeconds > ScheduledBuildTimeoutSeconds)
				{
					UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Timed out waiting for the scheduled Verse build to run; proceeding, results may be incomplete");
					OnComplete();
					return false;
				}

				WaitHeartbeat.Tick(FPlatformTime::Seconds());
				return true;
			}), 0.0f);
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
