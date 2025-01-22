// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/FastReferenceCollector.h"

class IMemoryUsageInfoProvider;

namespace MemoryUsageQueries::Internal
{

class FMemoryUsageReferenceProcessor : public FSimpleReferenceProcessorBase
{
private:
	struct FAssetSet
	{
		TBitArray<> Excluded;
		TBitArray<> ReachableExcluded;
	};
	TArray<FAssetSet> AssetSets;

	TBitArray<> ReachableFull;

	TArray<UObject*> RootSetPackages;

	int PassesLeft = 1;
	bool bFirstPass = true;

	bool NeedsAnotherPass() const { return PassesLeft > 0; }
	void ProgressToNextPass() { bFirstPass = false; --PassesLeft; }
public:
	struct FRemovablePackagesInfo
	{
		TConstArrayView<FName> Assets;
		TSet<FName> RemovablePackages;
	};

	FMemoryUsageReferenceProcessor();

	void AddAssetSet(TConstArrayView<FName> PackageNames);
	void PerformReachabilityAnalysis();
	void GetUnreachablePackages(int AssetSetIdx, TSet<FName>& OutUnreachablePackages) const;
	void GetUnreachablePackages(TArrayView<FRemovablePackagesInfo> OutUnreachablePackages) const;

	// FSimpleReferenceProcessorBase interface
	void HandleTokenStreamObjectReference(UE::GC::FWorkerContext& Context, const UObject* ReferencingObject, UObject*& Object, UE::GC::FTokenId TokenIndex, const EGCTokenType TokenType, bool bAllowReferenceElimination);
};

using FMemoryUsageReferenceCollector = UE::GC::TDefaultCollector<FMemoryUsageReferenceProcessor>;

bool GetLongName(FStringView ShortPackageName, FName& OutLongPackageName, FOutputDevice* ErrorOutput = GLog);
bool GetLongNames(const TArray<FString>& PackageNames, TSet<FName>& OutLongPackageNames, FOutputDevice* ErrorOutput = GLog);

void GetDependenciesCombined(const TArray<FName>& PackageNames, TSet<FName>& OutDependencies);
void GetDependenciesShared(const TArray<FName>& PackageNames, TSet<FName>& OutDependencies);

// Get Packages that would be GC'd if PackagesToUnload were unloaded
void GetRemovablePackages(const TArray<FName>& PackagesToUnload, TSet<FName>& OutRemovablePackages);

// Get Packages that would not be GC'd if PackagesToUnload were unloaded
void GetUnremovablePackages(const TArray<FName>& PackagesToUnload, TSet<FName>& OutUnremovablePackages);

void GetRemovablePackagesBulk(TArrayView<FMemoryUsageReferenceProcessor::FRemovablePackagesInfo> Infos);

void GetTransitiveDependencies(FName PackageName, TSet<FName>& OutDependencies);

void SortPackagesBySize(const IMemoryUsageInfoProvider* MemoryUsageInfoProvider, const TSet<FName>& Packages, TMap<FName, uint64>& OutPackagesWithSize);
void GetPackagesSize(const IMemoryUsageInfoProvider* MemoryUsageInfoProvider, const TSet<FName>& Packages, TMap<FName, uint64>& OutPackagesWithSize);

void RemoveNonExistentPackages(TMap<FName, uint64>& OutPackagesWithSize);
void RemoveFilteredPackages(TMap<FName, uint64>& OutPackagesWithSize, const FString& AssetSubstring);

void PrintTagsWithSize(FOutputDevice& Ar, const TMap<FName, uint64>& TagsWithSize, const TCHAR* Name, bool bTruncate = false, int32 Limit = -1, bool bCSV = false);

} // namespace MemoryUsageQueries::Internal
