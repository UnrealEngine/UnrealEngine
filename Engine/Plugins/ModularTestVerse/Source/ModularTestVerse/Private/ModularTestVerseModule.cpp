// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#if WITH_MODULAR_TEST_RUNNER

#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Ticker.h"
#include "E2E/MTFWaitHeartbeat.h"
#include "Features/IModularFeatures.h"
#include "HAL/PlatformTime.h"
#include "IModularTestContentPreparer.h"
#include "IModularTestDiscoveryProvider.h"
#include "Interfaces/IPluginManager.h"
#include "IVerseNativeModule.h"
#include "Misc/PackageName.h"
#include "ModularTestLog.h"
#include "MTFTimeoutTypes.h"
#include "SolarisCVars.h"
#include "SolarisLoadCompilerModule.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseNativeTypeDesc.h"

class AUTORTFM_DISABLE FVerseTestDiscoveryProvider : public IModularTestDiscoveryProvider, public IModularTestContentPreparer
{
public:
	bool PrepareTestCompanion(const IPlugin& Plugin, FString& OutError) override
	{
		if (!Plugin.CanContainVerse())
		{
			return true;
		}

		// A JIT-forced process publishes its own VNI exports, so only a real cooked load needs the package on disk.
		if (GIsEditor || Verse::CVarForceCompileFramework.GetValueOnAnyThread() || Verse::CVarForceCompileVniPackages.GetValueOnAnyThread())
		{
			return true;
		}

		return VerifyCookedVniPackageExists(OutError);
	}

	void ReleaseTestCompanion(const IPlugin& Plugin) override
	{
		if (!Plugin.CanContainVerse())
		{
			return;
		}

		// Remove the cached root, or this content stays rooted until a reload reuses the same key - after the engine's own unmount-time leak check runs.
		const FString PackagePath(Verse::Names::GetUPackagePathForContent<TCHAR>(Plugin.GetName()));
		LoadedCookedVerseContentByPath.Remove(PackagePath);
	}

	void OnTestCompanionsMounted(const TArray<FString>& MountedTestCompanionNames, TFunction<void()> OnComplete) override
	{
		bool bHasVerseCompanions = false;
		TArray<FString> CookedVersePackages;

		IPluginManager& PM = IPluginManager::Get();
		for (const FString& Name : MountedTestCompanionNames)
		{
			TSharedPtr<IPlugin> Plugin = PM.FindPlugin(Name);
			if (!Plugin.IsValid() || !Plugin->CanContainVerse())
			{
				continue;
			}

			bHasVerseCompanions = true;

			const FString VersePackagePath(Verse::Names::GetUPackagePathForContent<TCHAR>(Name));
			if (FPackageName::DoesPackageExist(VersePackagePath))
			{
				CookedVersePackages.AddUnique(VersePackagePath);
			}
		}

		if (!bHasVerseCompanions)
		{
			OnComplete();
			return;
		}

		// Not compiling a cooked companion's own source - this drains Solaris's deferred plugin queue, registering ModularTestVerse's own compiled exports first.
		if (!ISolarisLoadCompilerModule::IsLoaded())
		{
			UE_LOGF(LogModularTest, Error, "[VerseDiscovery] SolarisLoadCompiler not loaded - cannot compile Verse tests");
			OnComplete();
			return;
		}

#if WITH_VERSE_COMPILER
		ScheduleVerseBuild(MoveTemp(CookedVersePackages), MoveTemp(OnComplete));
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
	// The cook mounts this plugin so its VNI cooks in; a cooked companion's imports cannot resolve without it.
	static bool VerifyCookedVniPackageExists(FString& OutError)
	{
		const FVniPackageDesc* VniPackage = IVerseNativeModule::Get().FindVniPackage(FName(UE_MODULE_NAME));
		if (!VniPackage)
		{
			OutError = FString::Printf(TEXT("%s registered no VNI package in this build"), TEXT(UE_MODULE_NAME));
			return false;
		}

		const FString VniPackagePath(Verse::Names::GetUPackagePathForVni<TCHAR>(VniPackage->Name.MountPointName, VniPackage->Name.CppModuleName));
		if (FPackageName::DoesPackageExist(VniPackagePath))
		{
			return true;
		}

		OutError = FString::Printf(TEXT("cooked VNI package %s is absent from this build, so a cooked Verse companion cannot resolve its imports against it - the cook that produced this build did not mount %s"), *VniPackagePath, TEXT(UE_MODULE_NAME));
		return false;
	}

	// A companion's freshly-loaded content is unreferenced until its own test runs; rooting the package alone doesn't protect its children from GC.
	inline static TMap<FString, TArray<TStrongObjectPtr<UObject>>> LoadedCookedVerseContentByPath;

	static void LoadCookedVersePackages(const TArray<FString>& CookedVersePackages)
	{
		for (const FString& PackagePath : CookedVersePackages)
		{
			// ReloadPackage can't regenerate a Solaris/VNI-compiled UClass export, so an already-resident package is taken as-is.
			UPackage* LoadedPackage = FindPackage(nullptr, *PackagePath);
			if (LoadedPackage)
			{
				UE_LOGF(LogModularTest, Log, "[VerseDiscovery] Using already-resident %ls", *PackagePath);
			}
			else
			{
				UE_LOGF(LogModularTest, Display, "[VerseDiscovery] Loading cooked Verse package %ls (not compiling companion source)", *PackagePath);
				LoadedPackage = LoadPackage(nullptr, *PackagePath, LOAD_None);
			}

			if (!LoadedPackage)
			{
				UE_LOGF(LogModularTest, Error, "[VerseDiscovery] Failed to load cooked Verse package %ls; check its mounted native dependencies and cooked imports", *PackagePath);
				continue;
			}

			TArray<TStrongObjectPtr<UObject>> RootedContent;
			RootedContent.Add(TStrongObjectPtr<UObject>(LoadedPackage));

			// MTF's discovery resolves classes via the asset registry's AssetCreated notifications, not live UClass reflection - fire it explicitly.
			ForEachObjectWithOuter(LoadedPackage, [&RootedContent](UObject* Object)
				{
					RootedContent.Add(TStrongObjectPtr<UObject>(Object));

					if (Object->IsA<UClass>())
					{
						FAssetRegistryModule::AssetCreated(Object);
					}
				});

			UE_LOGF(LogModularTest, Log, "[VerseDiscovery] Rooted %d object(s) under %ls", RootedContent.Num(), *PackagePath);
			LoadedCookedVerseContentByPath.Add(PackagePath, MoveTemp(RootedContent));
		}
	}

	struct FScheduledBuildOutcome
	{
		bool bCompleted = false;
		bool bHasFailures = false;
	};

	static void ScheduleVerseBuild(TArray<FString> CookedVersePackages, TFunction<void()> OnComplete)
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

		WaitForScheduledBuild(Outcome, MoveTemp(CookedVersePackages), MoveTemp(OnComplete));
	}

	static void WaitForScheduledBuild(const TSharedRef<FScheduledBuildOutcome>& Outcome, TArray<FString> CookedVersePackages, TFunction<void()> OnComplete)
	{
		static constexpr double ScheduledBuildBaseTimeoutSeconds = 300.0;

		const double ScheduledBuildTimeoutSeconds = ScheduledBuildBaseTimeoutSeconds * UE::MTF::GetEffectiveTimeoutScale();
		const double StartTime = FPlatformTime::Seconds();

		FMTFWaitHeartbeat WaitHeartbeat(TEXT("VerseScheduledBuild"), ScheduledBuildTimeoutSeconds, StartTime);

		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Outcome, StartTime, ScheduledBuildTimeoutSeconds, WaitHeartbeat, CookedVersePackages = MoveTemp(CookedVersePackages), OnComplete = MoveTemp(OnComplete)](float DeltaSeconds) mutable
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
						LoadCookedVersePackages(CookedVersePackages);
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
			IModularTestContentPreparer::FeatureName,
			static_cast<IModularTestContentPreparer*>(&VerseProvider));
		IModularFeatures::Get().RegisterModularFeature(
			IModularTestDiscoveryProvider::FeatureName,
			static_cast<IModularTestDiscoveryProvider*>(&VerseProvider));
	}

	void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(
			IModularTestContentPreparer::FeatureName,
			static_cast<IModularTestContentPreparer*>(&VerseProvider));
		IModularFeatures::Get().UnregisterModularFeature(
			IModularTestDiscoveryProvider::FeatureName,
			static_cast<IModularTestDiscoveryProvider*>(&VerseProvider));
	}

private:
	FVerseTestDiscoveryProvider VerseProvider;
};

IMPLEMENT_MODULE(FModularTestVerseModule, ModularTestVerse)

#else

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestVerse)

#endif // WITH_MODULAR_TEST_RUNNER
