// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "WorldPartition/ContentBundle/ContentBundlePaths.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "WorldPartition/ContentBundle/ContentBundleBase.h"
#include "WorldPartition/ContentBundle/ContentBundleDescriptor.h"
#include "WorldPartition/ContentBundle/ContentBundleLog.h"
#include "Misc/Paths.h"
#include "AssetRegistry/AssetData.h"
#include "ExternalPackageHelper.h"

#if WITH_EDITOR
#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor/IEditorPackageToolsProvider.h"
#include "Misc/PackagePath.h"
#include "Misc/StringBuilder.h"
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

FName ContentBundlePaths::GetContentBundleGuidsAssetRegistryTag()
{
	static FName ContentBundleAssetRegistryTag(ContentBundleAssetRegistryTagString);
 
	return ContentBundleAssetRegistryTag;
}

void ContentBundlePaths::AddRegistryTags(FAssetRegistryTagsContext Context, TArray<FGuid>& ContentBundleGuids)
{
	if (ContentBundleGuids.Num() > 0)
	{
		FString ContentBundleGuidsStr = FString::JoinBy(ContentBundleGuids, TEXT(","), [&](const FGuid& Guid) { return Guid.ToString(); });
		Context.AddTag(UObject::FAssetRegistryTag(ContentBundlePaths::GetContentBundleGuidsAssetRegistryTag(), ContentBundleGuidsStr, UObject::FAssetRegistryTag::TT_Hidden));
	}
}

TArray<FGuid> ContentBundlePaths::ParseContentBundleGuids(const FAssetData& AssetData)
{
	FString ContentBundleGuidsStr;
	if (AssetData.GetTagValue(ContentBundlePaths::GetContentBundleGuidsAssetRegistryTag(), ContentBundleGuidsStr))
	{
		return ParseContentBundleGuids(ContentBundleGuidsStr);
	}
	else
	{
		return TArray<FGuid>();
	}
}

TArray<FGuid> ContentBundlePaths::ParseContentBundleGuids(const FString& ContentBundleGuidsStr)
{
	TArray<FGuid> ContentBundleGuids;
	TArray<FString> ContentBundleGuidsStrArray;

	ContentBundleGuidsStr.ParseIntoArray(ContentBundleGuidsStrArray, TEXT(","));
	for (const FString& GuidStr : ContentBundleGuidsStrArray)
	{
		FGuid ContentBundleGuid;
		if (FGuid::Parse(GuidStr, ContentBundleGuid))
		{
			ContentBundleGuids.Add(ContentBundleGuid);
		}
	}

	return ContentBundleGuids;
}

FString ContentBundlePaths::GetCookedContentBundleLevelFolder(const FContentBundleBase& ContentBundle)
{
	TStringBuilderWithBuffer<TCHAR, NAME_SIZE> GeneratedContentBundleLevelFolder;
	GeneratedContentBundleLevelFolder += TEXT("/");
	GeneratedContentBundleLevelFolder += ContentBundle.GetDescriptor()->GetPackageRoot();
	GeneratedContentBundleLevelFolder += TEXT("/CB/");
	GeneratedContentBundleLevelFolder += GetRelativeLevelFolder(ContentBundle);
	GeneratedContentBundleLevelFolder += TEXT("/");

	FString Result = *GeneratedContentBundleLevelFolder;
	FPaths::RemoveDuplicateSlashes(Result);
	return Result;
}

FString ContentBundlePaths::GetRelativeLevelFolder(const FContentBundleBase& ContentBundle)
{
	const UWorld* InjectedWorld = ContentBundle.GetInjectedWorld();
	FString WorldPackageName = InjectedWorld->GetPackage()->GetName();

	UE_CLOGF(!FPackageName::IsValidPath(WorldPackageName), LogContentBundle, Warning, "Invalid world package name '%ls' (maybe not yet mounted), Content Bundle won't work as expected", *WorldPackageName);

	FString PackageRoot, PackagePath, PackageName;
	FPackageName::SplitPackageName(WorldPackageName, &PackageRoot, &PackagePath, &PackageName);

	TStringBuilderWithBuffer<TCHAR, NAME_SIZE> RelativeLevelFolder;
	RelativeLevelFolder += PackagePath;
	RelativeLevelFolder += PackageName;
	RelativeLevelFolder += TEXT("/");

	return *RelativeLevelFolder;
}

#if WITH_EDITOR

FString ContentBundlePaths::MakeExternalActorPackagePath(const FString& ContentBundleExternalActorFolder, const FString& ActorName)
{
	const FString ContentBundleExternalActor = ULevel::GetActorPackageName(ContentBundleExternalActorFolder, EActorPackagingScheme::Reduced, *ActorName);
	check(IsAContentBundleExternalActorPackagePath(ContentBundleExternalActor));
	return ContentBundleExternalActor;
}

bool ContentBundlePaths::IsAContentBundleExternalActorPackagePath(FStringView InPackagePath)
{
	return GetContentBundleGuidFromExternalActorPackagePath(InPackagePath).IsValid();
}

FStringView ContentBundlePaths::GetRelativeExternalActorPackagePath(FStringView InContentBundleExternalActorPackagePath)
{
	FStringView RelativeContentBundlePath = GetActorPathRelativeToExternalActors(InContentBundleExternalActorPackagePath);
	if (!RelativeContentBundlePath.IsEmpty())
	{
		check(RelativeContentBundlePath.Left(GetContentBundleFolder().Len()).Equals(GetContentBundleFolder()));
		RelativeContentBundlePath = RelativeContentBundlePath.RightChop(GetContentBundleFolder().Len());
		if (!RelativeContentBundlePath.IsEmpty())
		{
			return RelativeContentBundlePath.RightChop(RelativeContentBundlePath.Find(TEXT("/")));
		}
	}
	
	return FStringView();
}

FGuid ContentBundlePaths::GetContentBundleGuidFromExternalActorPackagePath(FStringView InContentBundleExternalActorPackagePath)
{
	FGuid Result;

	FStringView RelativeContentBundlePath = GetActorPathRelativeToExternalActors(InContentBundleExternalActorPackagePath);
	if (!RelativeContentBundlePath.IsEmpty())
	{
		check(RelativeContentBundlePath.Left(GetContentBundleFolder().Len()).Equals(GetContentBundleFolder()));
		RelativeContentBundlePath = RelativeContentBundlePath.RightChop(GetContentBundleFolder().Len());
		if (!RelativeContentBundlePath.IsEmpty())
		{
			RelativeContentBundlePath= RelativeContentBundlePath.LeftChop(RelativeContentBundlePath.Len() - RelativeContentBundlePath.Find(TEXT("/")));
			verify(FGuid::Parse(FString(RelativeContentBundlePath), Result));
		}
	}

	return Result;
}

FStringView ContentBundlePaths::GetActorPathRelativeToExternalActors(FStringView InContentBundleExternalActorPackagePath)
{
	uint32 ExternalActorIdx = UE::String::FindFirst(InContentBundleExternalActorPackagePath, FPackagePath::GetExternalActorsFolderName(), ESearchCase::IgnoreCase);
	if (ExternalActorIdx != INDEX_NONE)
	{
		FStringView RelativeContentBundlePath = InContentBundleExternalActorPackagePath.RightChop(ExternalActorIdx + FCString::Strlen(FPackagePath::GetExternalActorsFolderName()));
		if (RelativeContentBundlePath.Left(GetContentBundleFolder().Len()).Equals(GetContentBundleFolder()))
		{
			return RelativeContentBundlePath;
		}
	}
	return FStringView();
}

bool ContentBundlePaths::BuildContentBundleExternalActorPath(const FString& InContenBundleMountPoint, const FGuid& InContentBundleGuid, FString& OutContentBundleRootPath)
{
	if (InContenBundleMountPoint.IsEmpty() || !InContentBundleGuid.IsValid())
	{
		return false;
	}

	TStringBuilderWithBuffer<TCHAR, NAME_SIZE> ContentBundleRootPathBuilder;
	ContentBundleRootPathBuilder += TEXT("/");
	ContentBundleRootPathBuilder += InContenBundleMountPoint;
	ContentBundleRootPathBuilder += GetContentBundleFolder();
	ContentBundleRootPathBuilder += InContentBundleGuid.ToString();
	ContentBundleRootPathBuilder += TEXT("/");
	
	OutContentBundleRootPath = *ContentBundleRootPathBuilder;

	return true;
}

bool ContentBundlePaths::BuildContentBundleActorsRootPath(const FString& InContenBundleMountPoint, const FGuid& InContentBundleGuid, FString& OutContentBundleRootPath)
{
	if (InContenBundleMountPoint.IsEmpty() || !InContentBundleGuid.IsValid())
	{
		return false;
	}

	TStringBuilderWithBuffer<TCHAR, NAME_SIZE> ContentBundleRootPathBuilder;
	ContentBundleRootPathBuilder += TEXT("/");
	ContentBundleRootPathBuilder += InContenBundleMountPoint;
	ContentBundleRootPathBuilder += TEXT("/");
	ContentBundleRootPathBuilder += FPackagePath::GetExternalActorsFolderName();
	ContentBundleRootPathBuilder += GetContentBundleFolder();
	ContentBundleRootPathBuilder += InContentBundleGuid.ToString();

	OutContentBundleRootPath = *ContentBundleRootPathBuilder;

	return true;
}

bool ContentBundlePaths::BuildActorDescContainerPackagePath(const FString& InContenBundleMountPoint, const FGuid& InContentBundleGuid, const FString& InLevelPackagePath, FString& OutContainerPackagePath)
{
	FString ContentBundleRootPath;
	if (!BuildContentBundleExternalActorPath(InContenBundleMountPoint, InContentBundleGuid, ContentBundleRootPath))
	{
		return false;
	}

	FString LevelRoot, LevelPackagePath, LevelName;
	if (FPackageName::SplitLongPackageName(InLevelPackagePath, LevelRoot, LevelPackagePath, LevelName))
	{
		TStringBuilderWithBuffer<TCHAR, NAME_SIZE> ContentBundleActorDescContainerPackage;
		ContentBundleActorDescContainerPackage += ContentBundleRootPath;
		ContentBundleActorDescContainerPackage += LevelPackagePath;
		ContentBundleActorDescContainerPackage += LevelName;

		OutContainerPackagePath = GEditorPackageToolsProvider->SanitizePackageName(*ContentBundleActorDescContainerPackage);
		return true;
	}

	return false;
}

FStringView ContentBundlePaths::GetRelativePath(FStringView InContentBundlePath)
{
	uint32 ContentBundleFolderIdx = UE::String::FindFirst(InContentBundlePath, GetContentBundleFolder(), ESearchCase::IgnoreCase);
	if (ContentBundleFolderIdx != INDEX_NONE)
	{
		FStringView RelativeContentBundlePath = InContentBundlePath.RightChop(ContentBundleFolderIdx + GetContentBundleFolder().Len());
		uint32 ContentBundleGuidEndIdx = UE::String::FindFirst(RelativeContentBundlePath, TEXT("/"), ESearchCase::IgnoreCase);
		if (ContentBundleGuidEndIdx != INDEX_NONE)
		{
			return RelativeContentBundlePath.RightChop(ContentBundleGuidEndIdx + 1); // + 1 to remove the "/"
		}
	}
	return FStringView();
}

bool ContentBundlePaths::IsAContentBundlePath(FStringView InContentBundlePath)
{
	return GetRelativePath(InContentBundlePath).Len() > 0;
}

void ContentBundlePaths::ForEachContentBundleLevelPackagePath(const FString& InLevelPackageName, TFunctionRef<void(const FString&)> Func)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ContentBundlePaths::ForEachContentBundleLevelPackagePath);

	UClass* GameFeatureDataClass = FindObject<UClass>(nullptr, TEXT("/Script/GameFeatures.GameFeatureData"));
	if (GameFeatureDataClass)
	{
		TArray<FAssetData> AssetsData;

		FARFilter Filter;
		Filter.bIncludeOnlyOnDiskAssets = false;
		Filter.ClassPaths = { GameFeatureDataClass->GetClassPathName() };
		Filter.bRecursiveClasses = true;
		Filter.bIncludeOnlyOnDiskAssets = IsRunningCookCommandlet();	// When cooking, only enumerate on-disk assets- avoids indeterministic results
		FExternalPackageHelper::GetSortedAssets(Filter, AssetsData);
		
		for (const FAssetData& AssetData : AssetsData)
		{
			TArray<FGuid> ContentBundleGuids;
			ContentBundleGuids = ParseContentBundleGuids(AssetData);

			if (ContentBundleGuids.Num())
			{
				const FString MountPoint = FPackageName::GetPackageMountPoint(AssetData.PackagePath.ToString()).ToString();

				for (const FGuid& ContentBundleGuid : ContentBundleGuids)
				{
					FString ContentBundleExternalActorPath;
					if (ContentBundlePaths::BuildActorDescContainerPackagePath(MountPoint, ContentBundleGuid, InLevelPackageName, ContentBundleExternalActorPath))
					{
						Func(ContentBundleExternalActorPath);
					}
				}
			}
		}
	}
}

namespace UE::Private::ContentBundleTargetWorlds
{
/**
 * Adds a (GameFeatureData package, world) pair to OutTargetWorlds for each outer world of the actors of each Content Bundle in
 * the asset registry tag of the GameFeatureData assets, excluding worlds under the mount point InMountPointName.
 * GetActorAssets returns the assets under a Content Bundle's external actors path. Pairs are added in lexical order, unique.
 */
static void CollectTargetWorlds(TConstArrayView<FAssetData> InGameFeatureDataAssets, FStringView InMountPointName,
	TFunctionRef<void(FName ActorsPath, TArray<FAssetData>& OutActorAssets)> GetActorAssets, TMultiMap<FName, FName>& OutTargetWorlds)
{
	const FString MountPointName(InMountPointName);
	TArray<TPair<FName, FName>> TargetWorlds;
	for (const FAssetData& GameFeatureDataAsset : InGameFeatureDataAssets)
	{
		for (const FGuid& ContentBundleGuid : ContentBundlePaths::ParseContentBundleGuids(GameFeatureDataAsset))
		{
			FString ActorsPath;
			if (!ContentBundlePaths::BuildContentBundleActorsRootPath(MountPointName, ContentBundleGuid, ActorsPath))
			{
				continue;
			}
			TArray<FAssetData> ActorAssets;
			GetActorAssets(FName(ActorsPath), ActorAssets);
			for (const FAssetData& ActorAsset : ActorAssets)
			{
				// The actor's package path does not have the mount point of its world, so the world comes from the outer path.
				const FName OuterPathName = ActorAsset.GetOptionalOuterPathName();
				if (OuterPathName.IsNone())
				{
					continue;
				}
				FNameBuilder OuterPath(OuterPathName);
				const FStringView WorldPackageName = FPackageName::ObjectPathToPackageName(OuterPath.ToView());
				if (!FPackageName::SplitPackageNameRoot(WorldPackageName, nullptr).Equals(InMountPointName, ESearchCase::IgnoreCase))
				{
					TargetWorlds.Emplace(GameFeatureDataAsset.PackageName, FName(WorldPackageName));
				}
			}
		}
	}

	Algo::Sort(TargetWorlds, [](const TPair<FName, FName>& A, const TPair<FName, FName>& B)
	{
		return A.Key != B.Key ? A.Key.LexicalLess(B.Key) : A.Value.LexicalLess(B.Value);
	});
	TargetWorlds.SetNum(Algo::Unique(TargetWorlds));
	for (const TPair<FName, FName>& TargetWorld : TargetWorlds)
	{
		OutTargetWorlds.AddUnique(TargetWorld.Key, TargetWorld.Value);
	}
}
}

void ContentBundlePaths::GetContentBundleTargetWorlds(FStringView InMountedAssetPath, TMultiMap<FName, FName>& OutTargetWorlds)
{
	const FStringView MountPointName = FPackageName::SplitPackageNameRoot(InMountedAssetPath, nullptr);
	const UClass* GameFeatureDataClass = FindObject<UClass>(nullptr, TEXT("/Script/GameFeatures.GameFeatureData"));
	if (MountPointName.IsEmpty() || !GameFeatureDataClass)
	{
		return;
	}
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	TStringBuilder<256> MountPath;
	MountPath << TEXT('/') << MountPointName;
	FARFilter GameFeatureDataFilter;
	GameFeatureDataFilter.PackagePaths.Add(FName(MountPath.ToView()));
	GameFeatureDataFilter.ClassPaths.Add(GameFeatureDataClass->GetClassPathName());
	GameFeatureDataFilter.bRecursivePaths = true;
	GameFeatureDataFilter.bRecursiveClasses = true;
	GameFeatureDataFilter.bIncludeOnlyOnDiskAssets = true;
	TArray<FAssetData> GameFeatureDataAssets;
	AssetRegistry.GetAssets(GameFeatureDataFilter, GameFeatureDataAssets);

	UE::Private::ContentBundleTargetWorlds::CollectTargetWorlds(GameFeatureDataAssets, MountPointName,
		[&AssetRegistry](FName ActorsPath, TArray<FAssetData>& OutActorAssets)
		{
			FARFilter ActorFilter;
			ActorFilter.PackagePaths.Add(ActorsPath);
			ActorFilter.bRecursivePaths = true;
			ActorFilter.bIncludeOnlyOnDiskAssets = true;
			AssetRegistry.GetAssets(ActorFilter, OutActorAssets);
		},
		OutTargetWorlds);
}

#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContentBundleTargetWorldsCollectTest, "System.Engine.WorldPartition.ContentBundle.TargetWorlds.Collect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FContentBundleTargetWorldsCollectTest::RunTest(const FString& Parameters)
{
	const FGuid BundleA(0xA, 1, 2, 3);
	const FGuid BundleB(0xB, 1, 2, 3);
	const FGuid BundleWithoutActors(0xC, 1, 2, 3);
	const FGuid UnlistedBundle(0xD, 1, 2, 3);
	const FName GameFeatureData1(TEXT("/MyPlugin/GameFeatureData1"));
	const FName GameFeatureData2(TEXT("/MyPlugin/GameFeatureData2"));
	const FName GameFeatureDataWithoutBundle(TEXT("/MyPlugin/GameFeatureData3"));

	auto MakeGameFeatureData = [](FName InPackageName, TConstArrayView<FGuid> InContentBundleGuids)
	{
		FAssetDataTagMap Tags;
		if (!InContentBundleGuids.IsEmpty())
		{
			Tags.Add(ContentBundlePaths::GetContentBundleGuidsAssetRegistryTag(),
				FString::JoinBy(InContentBundleGuids, TEXT(","), [](const FGuid& Guid) { return Guid.ToString(); }));
		}
		return FAssetData(InPackageName, FName(TEXT("/MyPlugin")), FPackageName::GetShortFName(InPackageName),
			FTopLevelAssetPath(TEXT("/Script/GameFeatures.GameFeatureData")), MoveTemp(Tags));
	};
	const TArray<FAssetData> GameFeatureDataAssets =
	{
		MakeGameFeatureData(GameFeatureData2, { BundleB }),
		MakeGameFeatureData(GameFeatureDataWithoutBundle, {}),
		MakeGameFeatureData(GameFeatureData1, { BundleB, BundleWithoutActors, BundleA }),
	};

	TMap<FName, TArray<FAssetData>> ActorAssetsByPath;
	auto AddActor = [this, &ActorAssetsByPath](const FGuid& InContentBundleGuid, const TCHAR* InOuterPathName)
	{
		FString ActorsPath;
		TestTrue(TEXT("The actors path of a Content Bundle is valid"), ContentBundlePaths::BuildContentBundleActorsRootPath(TEXT("MyPlugin"), InContentBundleGuid, ActorsPath));
		FAssetData ActorAsset;
		ActorAsset.SetOptionalOuterPathName(FName(InOuterPathName));
		ActorAssetsByPath.FindOrAdd(FName(ActorsPath)).Add(MoveTemp(ActorAsset));
	};
	AddActor(BundleA, TEXT("/BasePlugin/Maps/MapB.MapB:PersistentLevel"));
	AddActor(BundleA, TEXT("/BasePlugin/Maps/MapA.MapA:PersistentLevel"));
	AddActor(BundleA, TEXT("/BasePlugin/Maps/MapB.MapB:PersistentLevel"));
	AddActor(BundleA, TEXT("/MyPlugin/Maps/OwnMap.OwnMap:PersistentLevel"));
	AddActor(BundleA, TEXT("/myplugin/Maps/OwnMapOtherCase.OwnMapOtherCase:PersistentLevel"));
	AddActor(BundleA, TEXT("None"));
	AddActor(BundleB, TEXT("/BasePlugin/Maps/MapB.MapB:PersistentLevel"));
	AddActor(BundleB, TEXT("/MyPluginExtra/Maps/SiblingMap.SiblingMap:PersistentLevel"));
	AddActor(UnlistedBundle, TEXT("/BasePlugin/Maps/MapC.MapC:PersistentLevel"));

	TMultiMap<FName, FName> TargetWorlds;
	UE::Private::ContentBundleTargetWorlds::CollectTargetWorlds(GameFeatureDataAssets, TEXT("MyPlugin"),
		[&ActorAssetsByPath](FName ActorsPath, TArray<FAssetData>& OutActorAssets) { OutActorAssets = ActorAssetsByPath.FindRef(ActorsPath); },
		TargetWorlds);
	TArray<TPair<FName, FName>> Pairs;
	for (const TPair<FName, FName>& Pair : TargetWorlds)
	{
		Pairs.Add(Pair);
	}
	const TArray<TPair<FName, FName>> Expected =
	{
		{ GameFeatureData1, FName(TEXT("/BasePlugin/Maps/MapA")) },
		{ GameFeatureData1, FName(TEXT("/BasePlugin/Maps/MapB")) },
		{ GameFeatureData1, FName(TEXT("/MyPluginExtra/Maps/SiblingMap")) },
		{ GameFeatureData2, FName(TEXT("/BasePlugin/Maps/MapB")) },
		{ GameFeatureData2, FName(TEXT("/MyPluginExtra/Maps/SiblingMap")) },
	};
	TestTrue(TEXT("Each GameFeatureData gets the outer worlds of the actors of its Content Bundles, unique, sorted, not under the mount point; actors of unlisted bundles are ignored"),
		Pairs == Expected);

	TargetWorlds.Reset();
	ContentBundlePaths::GetContentBundleTargetWorlds(FStringView(), TargetWorlds);
	TestTrue(TEXT("An empty mount point has no target worlds"), TargetWorlds.IsEmpty());

	ContentBundlePaths::GetContentBundleTargetWorlds(TEXT("/NoSuchMountForContentBundleTargetWorldsTest/"), TargetWorlds);
	TestTrue(TEXT("A mount point without Content Bundles has no target worlds"), TargetWorlds.IsEmpty());
	return true;
}

#endif
