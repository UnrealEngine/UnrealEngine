// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EntityStreamingFwd.h"
#include "Streaming/EntityStreamingCellInterface.h"

class ULevel;
class UEntityStreamingCellAsset;

class FEntityStreamingCellEntity : public IEntityStreamingCellInterface
{
public:
	FEntityStreamingCellEntity(ULevel* InLevel);

private:
#if WITH_EDITOR
	//~Begin IEntityStreamingCellInterface interface
	virtual FWorldCookPackageSplitter::ISubSplitter* MakeCookPackageSplitter() override;
	virtual void ReleaseCookPackageSplitter(TNotNull<FWorldCookPackageSplitter::ISubSplitter*> CookPackageSplitter) override;
	//~End IEntityStreamingCellInterface interface

	//~Begin FGraphCompiler::ILinker interface
	virtual UEntityStreamingAssetUserData* Link(const FGraphCompiler::FIntermediateGraphTree& InIGT, EStreamingGenerationType InType) override;
	//~End FGraphCompiler::ILinker interface

	//~Begin FWorldCookPackageSplitter::ISubSplitter interface
	virtual TArray<ICookPackageSplitter::FGeneratedPackage> GetGenerateList(const UPackage* OwnerPackage) override;
	virtual TOptional<bool> RequiresEmptyPackageBeforePopulate(const UPackage* Package) override;
	virtual bool PopulateGeneratedPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) override;
	virtual bool PopulateGeneratorPackage(ICookPackageSplitter::FPopulateContext& PopulateContext) override;
	virtual TOptional<bool> SkipSaveGeneratorPackage(const UPackage* OwnerPackage) override { return TOptional<bool>(); }
	virtual void Teardown(ICookPackageSplitter::ETeardown Status) override;
	//~End FWorldCookPackageSplitter::ISubSplitter interface
#endif // WITH_EDITOR

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;

	ULevel* Level = nullptr;

#if WITH_EDITOR
	FGraphCompiler::FIntermediateGraphTree IGT;

	TSet<TObjectPtr<UPackage>> CookEntitiesCellsPackages;
	TArray<TObjectPtr<UEntityStreamingCellAsset>> CookCellAssets;
#endif // WITH_EDITOR
};