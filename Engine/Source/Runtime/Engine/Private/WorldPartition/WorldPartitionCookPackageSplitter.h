// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "WorldCookPackageSplitter.h"
#include "WorldPartition/Cook/WorldPartitionCookPackageContext.h"

class FWorldPartitionCookPackageSplitter : public FWorldCookPackageSplitter::FSubSplitter
{
public:
	FWorldPartitionCookPackageSplitter(TNotNull<const UWorld*> World)
		: FWorldCookPackageSplitter::FSubSplitter(World)
	{}

	//~Begin FWorldCookPackageSplitter::FSubSplitter interface
	virtual TArray<ICookPackageSplitter::FGeneratedPackage> GetGenerateList(const UPackage* OwnerPackage) override;
	virtual bool PopulateGeneratedPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) override;
	virtual bool PopulateGeneratorPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) override;
	virtual void Teardown(ICookPackageSplitter::ETeardown Status) override;
	//~End FWorldCookPackageSplitter::FSubSplitter interface

private:
	void BuildPackagesToGenerateList(TArray<ICookPackageSplitter::FGeneratedPackage>& PackagesToGenerate) const;
	
	FWorldPartitionCookPackageContext CookContext;
};

#endif