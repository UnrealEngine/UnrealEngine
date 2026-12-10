// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/AssetRegistryState.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/ARFilter.h"
#include "Misc/StringBuilder.h"
#endif


#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumerateAssetsPerformance, "System.AssetRegistry.AssetRegistryState.EnumerateAssetsPerformance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter);

bool FEnumerateAssetsPerformance::RunTest(const FString& Parameters)
{
	constexpr int32 NumAssets = 1000000;
	constexpr FStringView PackageNameDirStr = TEXTVIEW("/Engine/AssetRegistryStateTest");
	FName PackageNameDirName(PackageNameDirStr);
	FTopLevelAssetPath BlueprintClassPath(TEXT("/Script/Engine.Blueprint"));

	FAssetRegistryState State;

	FName PackageNameToQuery;
	// Construct the state with N assets
	for (int32 Index = 0; Index < NumAssets; ++Index)
	{
		TStringBuilder<256> PackageNameStr(InPlace, PackageNameDirStr, TEXT("/Package"), Index);
		TStringBuilder<16> AssetName(InPlace, TEXT("Package"), Index);
		FName PackageNameFName(PackageNameStr);
		FAssetData* AssetData = new FAssetData(PackageNameFName, PackageNameDirName, FName(AssetName), BlueprintClassPath);
		State.AddAssetData(AssetData);
		PackageNameToQuery = PackageNameFName;
	}

	FARCompiledFilter Filter;
	Filter.PackageNames.Add(PackageNameToQuery);
	Filter.ClassPaths.Add(BlueprintClassPath);
	Filter.bIncludeOnlyOnDiskAssets = true;

	TSet<FName> PackageNamesToSkip;

	// Run the performance test K times to get more profile data
	// Expected cost is 10ms per call, make sure that NumIterations*Cost < 1 second so this test doesn't take too long
	constexpr int32 NumIterations = 10;

	for (int32 IterationIndex = 0; IterationIndex < NumIterations; ++IterationIndex)
	{
		int32 Count = 0;
		State.EnumerateAssets(Filter, PackageNamesToSkip,
			[&Count](const FAssetData& AssetData)
			{
				++Count;
				return true;
			});
		// Force Count to be used so that compiler cannot optimize away the entire EnumerateAssets call
		TestEqual(TEXT("EnumerateAssets: Expected number of assets was found."), Count, 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoveAssetDatasTest, "System.AssetRegistry.AssetRegistryState.RemoveAssetDatas",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FRemoveAssetDatasTest::RunTest(const FString& Parameters)
{
	struct FExpectedAsset
	{
		FName PackageName;
		FName PackagePath;
		FTopLevelAssetPath ClassPath;
	};

	const FName PathA(TEXT("/Engine/AssetRegistryStateRemoveTest/A"));
	const FName PathB(TEXT("/Engine/AssetRegistryStateRemoveTest/B"));
	const FTopLevelAssetPath BlueprintClassPath(TEXT("/Script/Engine.Blueprint"));
	const FTopLevelAssetPath StaticMeshClassPath(TEXT("/Script/Engine.StaticMesh"));
	const FName AllPaths[] = { PathA, PathB };
	const FTopLevelAssetPath AllClasses[] = { BlueprintClassPath, StaticMeshClassPath };

	FAssetRegistryState State;
	TMap<FSoftObjectPath, FExpectedAsset> ExpectedAssets;
	TArray<FSoftObjectPath> AllAssets;
	TArray<FName> AllPackages;

	auto AddPackage = [&](FName PackagePath, const TCHAR* ShortName, int32 NumAssets)
		{
			FName PackageName(*WriteToString<256>(PackagePath, TEXT("/"), ShortName));
			State.CreateOrGetAssetPackageData(PackageName);
			AllPackages.Add(PackageName);
			TArray<FSoftObjectPath> PackageAssets;
			for (int32 Index = 0; Index < NumAssets; ++Index)
			{
				const FTopLevelAssetPath& ClassPath = Index % 2 == 0 ? BlueprintClassPath : StaticMeshClassPath;
				FAssetData* AssetData = new FAssetData(PackageName, PackagePath,
					FName(*WriteToString<64>(ShortName, TEXT("_"), Index)), ClassPath);
				State.AddAssetData(AssetData);
				FSoftObjectPath AssetPath = AssetData->GetSoftObjectPath();
				ExpectedAssets.Add(AssetPath, FExpectedAsset{ PackageName, PackagePath, ClassPath });
				AllAssets.Add(AssetPath);
				PackageAssets.Add(AssetPath);
			}
			return PackageAssets;
		};

	// Each package is chosen to reach a different branch of the per-package and per-path removal.
	TArray<FSoftObjectPath> RemoveAll = AddPackage(PathA, TEXT("RemoveAll"), 3);
	TArray<FSoftObjectPath> LeaveOne = AddPackage(PathB, TEXT("LeaveOne"), 3);
	TArray<FSoftObjectPath> RemoveOneOfTwo = AddPackage(PathB, TEXT("RemoveOneOfTwo"), 2);
	TArray<FSoftObjectPath> RemoveOnlyAsset = AddPackage(PathB, TEXT("RemoveOnlyAsset"), 1);
	TArray<FSoftObjectPath> Large = AddPackage(PathA, TEXT("Large"), 150);
	AddPackage(PathA, TEXT("Untouched"), 2);

	// Checks that each lookup structure reports exactly ExpectedAssets.
	auto Verify = [&](const TCHAR* Context)
		{
			TestEqual(FString::Printf(TEXT("%s: GetNumAssets"), Context), State.GetNumAssets(), ExpectedAssets.Num());

			TMap<FName, int32> CountByPackage;
			TMap<FName, int32> CountByPath;
			TMap<FTopLevelAssetPath, int32> CountByClass;
			for (const TPair<FSoftObjectPath, FExpectedAsset>& Pair : ExpectedAssets)
			{
				++CountByPackage.FindOrAdd(Pair.Value.PackageName);
				++CountByPath.FindOrAdd(Pair.Value.PackagePath);
				++CountByClass.FindOrAdd(Pair.Value.ClassPath);
			}

			for (const FSoftObjectPath& AssetPath : AllAssets)
			{
				TestEqual(FString::Printf(TEXT("%s: GetAssetByObjectPath(%s) found"), Context, *AssetPath.ToString()),
					State.GetAssetByObjectPath(AssetPath) != nullptr, ExpectedAssets.Contains(AssetPath));
			}

			auto CheckEnumerated = [&](const FString& What, int32 ExpectedCount, int32 EnumeratedCount, bool bAllExpected)
				{
					TestEqual(FString::Printf(TEXT("%s: %s count"), Context, *What), EnumeratedCount, ExpectedCount);
					TestTrue(FString::Printf(TEXT("%s: %s returned only expected assets"), Context, *What), bAllExpected);
				};

			TestEqual(FString::Printf(TEXT("%s: GetNumPackages"), Context), State.GetNumPackages(), CountByPackage.Num());
			for (FName PackageName : AllPackages)
			{
				int32 ExpectedCount = CountByPackage.FindRef(PackageName);
				TestEqual(FString::Printf(TEXT("%s: NumAssetsByPackageName(%s)"), Context, *PackageName.ToString()),
					State.NumAssetsByPackageName(PackageName), ExpectedCount);
				int32 EnumeratedCount = 0;
				bool bAllExpected = true;
				State.EnumerateAssetsByPackageName(PackageName, [&](const FAssetData* AssetData)
					{
						++EnumeratedCount;
						bAllExpected &= ExpectedAssets.Contains(AssetData->GetSoftObjectPath());
						return true;
					});
				CheckEnumerated(FString::Printf(TEXT("EnumerateAssetsByPackageName(%s)"), *PackageName.ToString()),
					ExpectedCount, EnumeratedCount, bAllExpected);
				// Package data is removed when the last asset in the package is removed.
				TestEqual(FString::Printf(TEXT("%s: GetAssetPackageData(%s) exists"), Context, *PackageName.ToString()),
					State.GetAssetPackageData(PackageName) != nullptr, ExpectedCount > 0);
			}

			for (FName PackagePath : AllPaths)
			{
				int32 EnumeratedCount = 0;
				bool bAllExpected = true;
				State.EnumerateAssetsByPackagePath(PackagePath, [&](const FAssetData* AssetData)
					{
						++EnumeratedCount;
						bAllExpected &= ExpectedAssets.Contains(AssetData->GetSoftObjectPath());
						return true;
					});
				CheckEnumerated(FString::Printf(TEXT("EnumerateAssetsByPackagePath(%s)"), *PackagePath.ToString()),
					CountByPath.FindRef(PackagePath), EnumeratedCount, bAllExpected);
			}

			for (const FTopLevelAssetPath& ClassPath : AllClasses)
			{
				FARCompiledFilter Filter;
				Filter.ClassPaths.Add(ClassPath);
				int32 EnumeratedCount = 0;
				bool bAllExpected = true;
				State.EnumerateAssets(Filter, TSet<FName>(), [&](const FAssetData& AssetData)
					{
						++EnumeratedCount;
						bAllExpected &= ExpectedAssets.Contains(AssetData.GetSoftObjectPath());
						return true;
					}, UE::AssetRegistry::EEnumerateAssetsFlags::AllowAll);
				CheckEnumerated(FString::Printf(TEXT("EnumerateAssets(Class=%s)"), *ClassPath.ToString()),
					CountByClass.FindRef(ClassPath), EnumeratedCount, bAllExpected);
			}
		};

	auto RemoveAndVerify = [&](const TCHAR* Context, TConstArrayView<FSoftObjectPath> PathsToRemove,
		bool bRemoveDependencyData)
		{
			State.RemoveAssetDatas(PathsToRemove, bRemoveDependencyData);
			for (const FSoftObjectPath& AssetPath : PathsToRemove)
			{
				ExpectedAssets.Remove(AssetPath);
			}
			Verify(Context);
		};

	Verify(TEXT("Initial"));

	RemoveAndVerify(TEXT("EmptyInput"), TConstArrayView<FSoftObjectPath>(), false);

	{
		// Fewer than the threshold at which RemoveAssetDatasImpl uses tasks. Packages are interleaved to test the
		// grouping by package, and the input includes a path that is not in the registry and a repeated path.
		TArray<FSoftObjectPath> PathsToRemove;
		PathsToRemove.Add(RemoveAll[0]);
		PathsToRemove.Add(LeaveOne[0]);
		PathsToRemove.Add(RemoveOneOfTwo[1]);
		PathsToRemove.Add(RemoveAll[1]);
		PathsToRemove.Add(FSoftObjectPath(TEXT("/Engine/AssetRegistryStateRemoveTest/A/NotInRegistry.NotInRegistry")));
		PathsToRemove.Add(RemoveOnlyAsset[0]);
		PathsToRemove.Add(LeaveOne[2]);
		PathsToRemove.Add(RemoveAll[2]);
		PathsToRemove.Add(RemoveAll[0]);
		RemoveAndVerify(TEXT("SingleThreaded"), PathsToRemove, true /* bRemoveDependencyData */);
	}

	{
		// At least the threshold at which RemoveAssetDatasImpl uses tasks.
		TArray<FSoftObjectPath> PathsToRemove;
		for (int32 Index = 0; Index < 120; ++Index)
		{
			PathsToRemove.Add(Large[Index]);
		}
		PathsToRemove.Add(Large[5]);
		// LeaveOne now has a single asset. With UE_ASSETREGISTRY_INDIRECT_ASSETDATA_POINTERS, its package list is
		// stored inline in the map rather than in an indirect array.
		PathsToRemove.Add(LeaveOne[1]);
		RemoveAndVerify(TEXT("MultiThreaded"), PathsToRemove, false /* bRemoveDependencyData */);
	}

	{
		TArray<FSoftObjectPath> PathsToRemove(Large.GetData() + 120, Large.Num() - 120);
		PathsToRemove.Add(RemoveOneOfTwo[0]);
		RemoveAndVerify(TEXT("RemoveRemaining"), PathsToRemove, false /* bRemoveDependencyData */);
	}

	return true;
}

#endif