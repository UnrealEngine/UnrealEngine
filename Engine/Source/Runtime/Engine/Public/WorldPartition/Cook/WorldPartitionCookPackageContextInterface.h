// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "Cooker/CookDependency.h"

class IWorldPartitionCookPackageGenerator;
class IWorldPartitionCookPackageObject;
struct FWorldPartitionCookPackage;
class AActor;

struct FWorldPartitionCookPackageContextParams
{
	TArray<TSubclassOf<AActor>> FilteredClasses;
	/** If not empty, only gather the packages whose root path is under this path (e.g. a plugin's "/MyPlugin/"). */
	FString GeneratedRootPathFilter;

	/** Whether a package to generate with the given root path passes GeneratedRootPathFilter. */
	bool IsGeneratedRootPathIncluded(FStringView InGeneratedRootPath) const
	{
		return GeneratedRootPathFilter.IsEmpty() || InGeneratedRootPath.StartsWith(GeneratedRootPathFilter, ESearchCase::IgnoreCase);
	}
};

class IWorldPartitionCookPackageContext
{
public:
	virtual ~IWorldPartitionCookPackageContext() = default;

	virtual void RegisterPackageCookPackageGenerator(IWorldPartitionCookPackageGenerator* Generator) = 0;
	virtual void UnregisterPackageCookPackageGenerator(IWorldPartitionCookPackageGenerator* Generator) = 0;

	virtual const FWorldPartitionCookPackage* AddPackageToGenerate(IWorldPartitionCookPackageGenerator* Generator, IWorldPartitionCookPackageObject* InCookPackageObject, const FString& Root, const FString& RelativePath) = 0;
	virtual FString GetGeneratedPackagePath(IWorldPartitionCookPackageObject* InCookPackageObject) const = 0;

	virtual bool GatherPackagesToCook(const FWorldPartitionCookPackageContextParams& Params = FWorldPartitionCookPackageContextParams()) = 0;
	virtual const FWorldPartitionCookPackageContextParams& GetParams() const = 0;

	virtual void ReportSaveDependency(UE::Cook::FCookDependency CookDependency) const = 0;
};

#endif
