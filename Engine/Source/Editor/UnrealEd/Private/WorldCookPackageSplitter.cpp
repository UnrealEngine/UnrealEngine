// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldCookPackageSplitter.h"

#if WITH_EDITOR
#include "Engine/World.h"
#include "Editor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "WorldPartition/WorldPartitionLog.h"

REGISTER_COOKPACKAGE_SPLITTER(FWorldCookPackageSplitter, UWorld);

namespace UE::Cook::WorldCookPackageSplitter
{

static FString GetPluginMountedAssetPath(FStringView PluginName)
{
	if (PluginName.IsEmpty())
	{
		return FString();
	}
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName))
	{
		return Plugin->GetMountedAssetPath();
	}
	return FString::Printf(TEXT("/%.*s/"), PluginName.Len(), PluginName.GetData());
}

/**
 * Return the mounted path of the plugin of a plugin-only DLC cook (e.g. "/MyPlugin/") if the owner package is outside of
 * it, otherwise return empty. Such a generator is split only for the generated packages under the plugin's mounted path,
 * and is not saved, because the cook does not cook packages outside of the plugin.
 */
static FStringView GetExternalGeneratorMountedAssetPath(bool bDLCPluginOnly, FStringView PluginMountedAssetPath,
	FStringView OwnerPackageName)
{
	if (!bDLCPluginOnly || PluginMountedAssetPath.IsEmpty()
		|| OwnerPackageName.StartsWith(PluginMountedAssetPath, ESearchCase::IgnoreCase))
	{
		return FStringView();
	}
	return PluginMountedAssetPath;
}

/** Whether a generated package with the given (non-empty) GeneratedRootPath is cooked for an external generator. */
static bool ShouldKeepGeneratedPackage(FStringView ExternalGeneratorMountedAssetPath, FStringView GeneratedRootPath)
{
	return ExternalGeneratorMountedAssetPath.IsEmpty()
		|| GeneratedRootPath.StartsWith(ExternalGeneratorMountedAssetPath, ESearchCase::IgnoreCase);
}

} // namespace UE::Cook::WorldCookPackageSplitter

TMap<UClass*, FWorldCookPackageSplitter::FSubSplitterFactory> FWorldCookPackageSplitter::RegisteredCookPackageSubSplitterFactories;

FWorldCookPackageSplitter::~FWorldCookPackageSplitter()
{
	check(!ReferencedWorld);
}

void FWorldCookPackageSplitter::RegisterCookPackageSubSplitterFactory(UClass* Class, FWorldCookPackageSplitter::FSubSplitterFactory Factory)
{
	check(!RegisteredCookPackageSubSplitterFactories.Contains(Class));
	RegisteredCookPackageSubSplitterFactories.Emplace(Class, MoveTemp(Factory));
}

void FWorldCookPackageSplitter::UnregisterCookPackageSubSplitterFactory(UClass* Class)
{
	check(RegisteredCookPackageSubSplitterFactories.Contains(Class));
	RegisteredCookPackageSubSplitterFactories.Remove(Class);
}

void FWorldCookPackageSplitter::OnWorldCleanup(UWorld* InWorld, bool bSessionEnded, bool bCleanupResources)
{
	checkf(InWorld != ReferencedWorld, TEXT("[Cook] %s is being cleaned up while still referenced by a package splitter."), *GetFullNameSafe(InWorld));
}

void FWorldCookPackageSplitter::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(ReferencedWorld);
}

FString FWorldCookPackageSplitter::GetReferencerName() const
{
	return TEXT("FWorldCookPackageSplitter");
}

bool FWorldCookPackageSplitter::ShouldSplit(UObject* SplitData)
{
	bool bResult = false;
	if (UWorld* World = Cast<UWorld>(SplitData))
	{
		ForEachRegisteredCookPackageSubSplitterFactories(
			[&bResult, World](const FWorldCookPackageSplitter::FSubSplitterFactory& WorldCookPackageSplitterFactory)
			{
				bResult = WorldCookPackageSplitterFactory.ShouldSplit(World);
				return !bResult;
			});
	}
	return bResult;
}

void FWorldCookPackageSplitter::ReportExternalGenerators(FStringView PluginName, TMultiMap<FName, FName>& OutExternalGenerators)
{
	const FString PluginMountedAssetPath = UE::Cook::WorldCookPackageSplitter::GetPluginMountedAssetPath(PluginName);
	if (PluginMountedAssetPath.IsEmpty())
	{
		return;
	}
	ForEachRegisteredCookPackageSubSplitterFactories(
		[&PluginMountedAssetPath, &OutExternalGenerators](const FWorldCookPackageSplitter::FSubSplitterFactory& WorldCookPackageSplitterFactory)
		{
			if (WorldCookPackageSplitterFactory.ReportExternalGenerators)
			{
				WorldCookPackageSplitterFactory.ReportExternalGenerators(PluginMountedAssetPath, OutExternalGenerators);
			}
		});
}

bool FWorldCookPackageSplitter::UseInternalReferenceToAvoidGarbageCollect()
{
	return true;
}

ICookPackageSplitter::EGeneratedRequiresGenerator FWorldCookPackageSplitter::DoesGeneratedRequireGenerator()
{
	return EGeneratedRequiresGenerator::Populate;
}

bool FWorldCookPackageSplitter::RequiresGeneratorPackageDestructBeforeResplit()
{
	return true;
}

bool FWorldCookPackageSplitter::RequiresEmptyPackageBeforePopulate(const UPackage* Package)
{
	TOptional<bool> Result;

	ForEachCookPackageSubSplitters(
		[Package, &Result](FWorldCookPackageSplitter::ISubSplitter* WorldCookPackageSplitter)
		{
			TOptional<bool> SubResult = WorldCookPackageSplitter->RequiresEmptyPackageBeforePopulate(Package);
			check(!SubResult.IsSet() || !Result.IsSet());
			// Only adopt a set sub-result; an unset SubResult must not clobber a value an earlier sub-splitter set.
			if (SubResult.IsSet())
			{
				Result = SubResult;
			}
		});

	if (Result.IsSet())
	{
		return *Result;
	}

	return ICookPackageSplitter::RequiresEmptyPackageBeforePopulate(Package);
}

void FWorldCookPackageSplitter::ReportGenerationManifest(FGenerationManifestContext& Context)
{
	using namespace UE::Cook::WorldCookPackageSplitter;

	const UPackage* OwnerPackage = Context.GetOwnerPackage();
	TNotNull<const UWorld*> OwnerWorld = CastChecked<const UWorld>(Context.GetOwnerObject());

	ReferencedWorld = const_cast<UWorld*>(NotNullGet(OwnerWorld));

	check(!bInitializedPhysicsSceneForSave && !bForceInitializedWorld);
	bInitializedPhysicsSceneForSave = GEditor->InitializePhysicsSceneForSaveIfNecessary(ReferencedWorld, bForceInitializedWorld);

	check(!CookPackageSubSplitters.Num());
	ForEachRegisteredCookPackageSubSplitterFactories(
		[this, OwnerWorld](const FWorldCookPackageSplitter::FSubSplitterFactory& WorldCookPackageSplitterFactory)
		{
			if (WorldCookPackageSplitterFactory.ShouldSplit(OwnerWorld))
			{
				CookPackageSubSplitters.Add({ &WorldCookPackageSplitterFactory, WorldCookPackageSplitterFactory.MakeInstance(OwnerWorld) });
			}
		});
	check(CookPackageSubSplitters.Num());

	ICookPackageSplitter::FGenerationManifest Manifest;
	TOptional<bool> SkipSaveGeneratorPackage;

	const FString OwnerPackageName = OwnerPackage->GetName();
	const FString PluginMountedAssetPath = Context.IsDLCPluginOnly() ? GetPluginMountedAssetPath(Context.GetDLCPluginName()) : FString();
	const FStringView ExternalGeneratorMountedAssetPath = GetExternalGeneratorMountedAssetPath(Context.IsDLCPluginOnly(),
		PluginMountedAssetPath, OwnerPackageName);
	int32 NumDroppedPackages = 0;

	ForEachCookPackageSubSplitters(
		[this, &Manifest, &SkipSaveGeneratorPackage, &OwnerPackageName, ExternalGeneratorMountedAssetPath, &NumDroppedPackages, OwnerPackage]
		(FWorldCookPackageSplitter::ISubSplitter* WorldCookPackageSplitter)
		{
			const TArray<ICookPackageSplitter::FGeneratedPackage> GenerateList =
				WorldCookPackageSplitter->GetGenerateList(OwnerPackage, ExternalGeneratorMountedAssetPath);
			
			Manifest.GeneratedPackages.Reserve(Manifest.GeneratedPackages.Num() + GenerateList.Num());
			for (const ICookPackageSplitter::FGeneratedPackage& GeneratePackage : GenerateList)
			{
				ICookPackageSplitter::FGeneratedPackage LocalGeneratePackage(GeneratePackage);

				if (LocalGeneratePackage.GeneratedRootPath.IsEmpty())
				{
					LocalGeneratePackage.GeneratedRootPath = OwnerPackageName;
				}

				if (!ShouldKeepGeneratedPackage(ExternalGeneratorMountedAssetPath, LocalGeneratePackage.GeneratedRootPath))
				{
					++NumDroppedPackages;
					continue;
				}

				Manifest.GeneratedPackages.Add(LocalGeneratePackage);

				const TPair<FName, FName> FullPackageName = { *LocalGeneratePackage.GeneratedRootPath, *LocalGeneratePackage.RelativePath };
				check(!SplittersGenerateListMap.Contains(FullPackageName));
				SplittersGenerateListMap.Add(FullPackageName, WorldCookPackageSplitter);
			}

			// Any sub-splitter can disable save of the map
			TOptional<bool> SkipSave = WorldCookPackageSplitter->SkipSaveGeneratorPackage(OwnerPackage);
			if (SkipSave.IsSet())
			{
				if (SkipSaveGeneratorPackage.IsSet() && SkipSave.GetValue() != SkipSaveGeneratorPackage.GetValue())
				{
					UE_LOGF(LogWorldPartition, Error, "[Cook][ReportGenerationManifest] At least 2 sub-splitters disagree on whether to skip the generator package save, which also means 2 sub-splitters are attempting to handle the same package. It will stay enabled as a consequence.");
					SkipSaveGeneratorPackage = false; // Do not skip, as this will avoid missing packages and be easier to debug for unconcerned users.
				}
				else
				{
					SkipSaveGeneratorPackage = SkipSave.GetValue();
				}
			}
		});

	// If any sub-splitter requested that we skip the generator package save, and none requested that we keep it, disable the save. Otherwise the default is to save.
	Manifest.bCookSaveGeneratorPackage = !SkipSaveGeneratorPackage.Get(false);

	if (!ExternalGeneratorMountedAssetPath.IsEmpty())
	{
		Manifest.bCookSaveGeneratorPackage = false;
		UE_CLOGF(NumDroppedPackages > 0, LogWorldPartition, Error,
			"[Cook][ReportGenerationManifest] %ls is outside of plugin %ls and is split only for the plugin's packages, but its sub-splitters reported %d packages outside of %.*ls. They are not cooked.",
			*OwnerPackageName, *Context.GetDLCPluginName(), NumDroppedPackages, ExternalGeneratorMountedAssetPath.Len(), ExternalGeneratorMountedAssetPath.GetData());
		UE_LOGF(LogWorldPartition, Display,
			"[Cook][ReportGenerationManifest] %ls is outside of plugin %ls: it is not saved, and only its %d generated packages under %.*ls are cooked.",
			*OwnerPackageName, *Context.GetDLCPluginName(), Manifest.GeneratedPackages.Num(), ExternalGeneratorMountedAssetPath.Len(), ExternalGeneratorMountedAssetPath.GetData());
	}

	FWorldDelegates::OnWorldCleanup.AddRaw(this, &FWorldCookPackageSplitter::OnWorldCleanup);

	Context.SetGenerationManifest(MoveTemp(Manifest));
}

bool FWorldCookPackageSplitter::PopulateGeneratedPackage(FPopulateContext& PopulateContext)
{
	const ICookPackageSplitter::FGeneratedPackageForPopulate* TargetGeneratedPackage = PopulateContext.GetTargetGeneratedPackage();
	const TPair<FName, FName> FullPackageName = { *TargetGeneratedPackage->GeneratedRootPath, *TargetGeneratedPackage->RelativePath };
	ISubSplitter* SubSplitter = SplittersGenerateListMap.FindChecked(FullPackageName);
	return SubSplitter->PopulateGeneratedPackage(PopulateContext);
}

bool FWorldCookPackageSplitter::PopulateGeneratorPackage(FPopulateContext& PopulateContext)
{
	bool bResult = false;
	ForEachCookPackageSubSplitters(
		[&bResult, &PopulateContext](FWorldCookPackageSplitter::ISubSplitter* WorldCookPackageSplitter)
		{
			bResult = WorldCookPackageSplitter->PopulateGeneratorPackage(PopulateContext);
			return bResult;
		});
	return bResult;
}

void FWorldCookPackageSplitter::OnOwnerReloaded(UPackage* OwnerPackage, UObject* OwnerObject)
{
	check(!ReferencedWorld);
}

void FWorldCookPackageSplitter::Teardown(ICookPackageSplitter::ETeardown Status)
{
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);

	ForEachCookPackageSubSplitters(
		[Status](FWorldCookPackageSplitter::ISubSplitter* WorldCookPackageSplitter)
		{
			WorldCookPackageSplitter->Teardown(Status);
		});

	SplittersGenerateListMap.Empty();

	for (const TPair<const FWorldCookPackageSplitter::FSubSplitterFactory*, ISubSplitter*>& CookPackageSubSplitterPair : CookPackageSubSplitters)
	{
		CookPackageSubSplitterPair.Key->ReleaseInstance(ReferencedWorld, CookPackageSubSplitterPair.Value);
	}
	CookPackageSubSplitters.Empty();

	if (bInitializedPhysicsSceneForSave)
	{
		GEditor->CleanupPhysicsSceneThatWasInitializedForSave(ReferencedWorld, bForceInitializedWorld);
		bInitializedPhysicsSceneForSave = false;
		bForceInitializedWorld = false;
	}

	ReferencedWorld = nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorldCookPackageSplitterExternalGeneratorTest,
	"System.Core.Cooker.WorldCookPackageSplitter.ExternalGenerator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWorldCookPackageSplitterExternalGeneratorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook::WorldCookPackageSplitter;

	const FStringView Mount = TEXTVIEW("/MyPlugin/");
	TestTrue(TEXT("Not a plugin-only cook: never an external generator"),
		GetExternalGeneratorMountedAssetPath(false, Mount, TEXTVIEW("/BasePlugin/Maps/MapA")).IsEmpty());
	TestTrue(TEXT("Owner inside the plugin: not an external generator"),
		GetExternalGeneratorMountedAssetPath(true, Mount, TEXTVIEW("/MyPlugin/Maps/OwnMap")).IsEmpty());
	TestTrue(TEXT("Owner inside the plugin, other case: not an external generator"),
		GetExternalGeneratorMountedAssetPath(true, Mount, TEXTVIEW("/myplugin/Maps/OwnMap")).IsEmpty());
	TestEqual(TEXT("Owner outside the plugin: external generator filtered to the plugin's mount"),
		FString(GetExternalGeneratorMountedAssetPath(true, Mount, TEXTVIEW("/BasePlugin/Maps/MapA"))), FString(Mount));
	TestEqual(TEXT("Owner in a plugin whose name starts with the plugin's name: external generator"),
		FString(GetExternalGeneratorMountedAssetPath(true, Mount, TEXTVIEW("/MyPluginExtra/Maps/MapA"))), FString(Mount));
	TestTrue(TEXT("No plugin mount: not an external generator"),
		GetExternalGeneratorMountedAssetPath(true, FStringView(), TEXTVIEW("/BasePlugin/Maps/MapA")).IsEmpty());

	TestTrue(TEXT("Not an external generator: every package is kept"),
		ShouldKeepGeneratedPackage(FStringView(), TEXTVIEW("/BasePlugin/Maps/MapA")));
	TestTrue(TEXT("External generator: a package under the plugin's mount is kept"),
		ShouldKeepGeneratedPackage(Mount, TEXTVIEW("/MyPlugin/EDL/70D7A16C/BasePlugin/Maps/MapA")));
	TestFalse(TEXT("External generator: a package of the generator (empty root, i.e. the owner's name) is dropped"),
		ShouldKeepGeneratedPackage(Mount, TEXTVIEW("/BasePlugin/Maps/MapA")));
	TestFalse(TEXT("External generator: a package of another plugin is dropped"),
		ShouldKeepGeneratedPackage(Mount, TEXTVIEW("/OtherPlugin/EDL/12345678/BasePlugin/Maps/MapA")));
	TestFalse(TEXT("External generator: a package of a plugin whose name starts with the plugin's name is dropped"),
		ShouldKeepGeneratedPackage(Mount, TEXTVIEW("/MyPluginExtra/EDL/12345678/BasePlugin/Maps/MapA")));

	FString PluginMountedAssetPath = GetPluginMountedAssetPath(TEXTVIEW("NoSuchPluginForWorldCookPackageSplitterTest"));
	TestEqual(TEXT("An unknown plugin's mounted path is /<Name>/"), PluginMountedAssetPath,
		FString(TEXT("/NoSuchPluginForWorldCookPackageSplitterTest/")));
	TestTrue(TEXT("No plugin name: no mounted path"), GetPluginMountedAssetPath(FStringView()).IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
#endif // WITH_EDITOR