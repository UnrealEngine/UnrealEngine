// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/Entity/EntityStreamingCellEntity.h"
#include "Streaming/Entity/AssetUserDataEntity.h"
#include "Streaming/EntityStreamingCellAsset.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "EntityStreamingFwd.h"
#include "EntityStreamingLog.h"
#include "Entity.h"
#include "Engine/Level.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/UObjectGlobals.h"

FEntityStreamingCellEntity::FEntityStreamingCellEntity(ULevel* InLevel)
	:Level(InLevel)
{}

#if WITH_EDITOR
UEntityStreamingAssetUserData* FEntityStreamingCellEntity::Link(const FGraphCompiler::FIntermediateGraphTree& InIGT, EStreamingGenerationType InType)
{
	UEntityStreamingAssetUserDataEntity* EntityStreamingAssetUserData = nullptr;

	IGT = InIGT;

	if (InType == EStreamingGenerationType::PlayInEditor || InType == EStreamingGenerationType::EditorGame || InType == EStreamingGenerationType::Cooking)
	{
		EntityStreamingAssetUserData = NewObject<UEntityStreamingAssetUserDataEntity>(Level);

		// during cooking, remaining work will be done through the FWorldCookPackageSplitter::ISubSplitter interface.
		if (InType != EStreamingGenerationType::Cooking)
		{
			EntityStreamingAssetUserData->UncookedContext = MakeUnique<UEntityStreamingAssetUserData::FUncookedContext>();
			EntityStreamingAssetUserData->UncookedContext->CellEntityMap.Reserve(IGT.Num());
			EntityStreamingAssetUserData->InstancingContext = MakeUnique<FLinkerInstancingContext>();

			// Reserve space for entity cells
			EntityStreamingAssetUserData->StreamingCells.Reserve(IGT.Num());

			// Add entity cells
			for (const FGraphCompiler::FCellNode& CellNode : IGT)
			{
				FEntityStreamingCell& EntityStreamingCell = EntityStreamingAssetUserData->StreamingCells.Add_GetRef(
				{
					.Guid = CellNode.Guid,
					.Bounds = CellNode.Bounds,
					.bIsSpatial = CellNode.bIsSpatial,
					.StreamingDistance = CellNode.StreamingDistance,
					.Assets = CellNode.Assets,
					.Dependents = CellNode.Dependents,
					.Prerequisites = CellNode.Prerequisites,
					.Filters = CellNode.Filters
				});

				UEntityStreamingAssetUserData::FUncookedContext::FCell& UncookedCell = EntityStreamingAssetUserData->UncookedContext->CellEntityMap.FindOrAdd(EntityStreamingCell.Guid);

				TSet<FName> CellPackages;
				CellPackages.Reserve(CellNode.Entities.Num());
				for (const FGraphCompiler::FCellNode::FEntity& Entity : CellNode.Entities)
				{
					UncookedCell.Entities.Add(
					{
						.Package = Entity.Package,
						.Path = Entity.Path,
					});

					CellPackages.Add(Entity.Package);
				}

				for (const FGraphCompiler::FCellNode::FEntity& InnerEntity : CellNode.InnerEntities)
				{
					UncookedCell.InnerEntities.Add(
					{
						.Package = InnerEntity.Package,
						.Path = InnerEntity.Path,
					});

					CellPackages.Add(InnerEntity.Package);
				}

				UncookedCell.Packages = CellPackages.Array();
			}

			if (InType == EStreamingGenerationType::PlayInEditor)
			{
				for (const FEntityStreamingCell& EntityStreamingCell : EntityStreamingAssetUserData->StreamingCells)
				{
					UEntityStreamingAssetUserData::FUncookedContext::FCell& UncookedCell = EntityStreamingAssetUserData->UncookedContext->CellEntityMap.FindChecked(EntityStreamingCell.Guid);
					UncookedCell.InstancingContext = EntityStreamingAssetUserData->InstancingContext.Get();

					const UPackage* LevelPackage = Level->GetPackage();
					const FName LoadedLevelPackage = LevelPackage->GetLoadedPath().GetPackageFName();

					for (FName UncookedPackage : UncookedCell.Packages)
					{
						if (UncookedPackage != LoadedLevelPackage)
						{
							FString InstancedUncookedPackage = UncookedPackage.ToString();
							verify(InstancedUncookedPackage.RemoveFromStart(LoadedLevelPackage.ToString()));
							InstancedUncookedPackage.InsertAt(0, LevelPackage->GetName());
							UncookedCell.InstancingContext->AddPackageMapping(UncookedPackage, *UWorld::ConvertToPIEPackageName(InstancedUncookedPackage, LevelPackage->GetPIEInstanceID()));
						}
					}
				}
			}
		}

		Level->AddAssetUserData(EntityStreamingAssetUserData);
	}

	return EntityStreamingAssetUserData;
}

FWorldCookPackageSplitter::ISubSplitter* FEntityStreamingCellEntity::MakeCookPackageSplitter()
{
	return this;
}

void FEntityStreamingCellEntity::ReleaseCookPackageSplitter(TNotNull<FWorldCookPackageSplitter::ISubSplitter*> CookPackageSplitter)
{
	check(CookPackageSplitter == this);
}

TArray<ICookPackageSplitter::FGeneratedPackage> FEntityStreamingCellEntity::GetGenerateList(const UPackage* OwnerPackage)
{
	TArray<ICookPackageSplitter::FGeneratedPackage> GeneratedPackages;

	// Reserve space for entity cells
	GeneratedPackages.Reserve(IGT.Num());

	auto CreatedGeneratedCellPackage = [&GeneratedPackages, &OwnerPackage](const FGuid& CellGuid) -> UPackage*
	{
		ICookPackageSplitter::FGeneratedPackage GeneratedPackage;
		GeneratedPackage.GeneratedRootPath = OwnerPackage->GetName();
		GeneratedPackage.RelativePath = CellGuid.ToString(EGuidFormats::Base36Encoded);
		GeneratedPackage.SetCreateAsMap(false);
		GeneratedPackages.Add(GeneratedPackage);

		const FString GeneratedPackageName = ICookPackageSplitter::ConstructGeneratedPackageName(*GeneratedPackage.GeneratedRootPath, *GeneratedPackage.RelativePath);
		UPackage* CookGeneratedPackage = CreatePackage(*GeneratedPackageName);
		CookGeneratedPackage->SetLoadedPath(FPackagePath::FromPackageNameChecked(GeneratedPackageName));

		return CookGeneratedPackage;
	};

	// Process entity cells from IGT - declare packages for cells with prerequisites
	for (const FGraphCompiler::FCellNode& CellNode : IGT)
	{
		if (CellNode.Prerequisites.Num())
		{
			UPackage* CookGeneratedPackage = CreatedGeneratedCellPackage(CellNode.Guid);

			// Track this as an entity cell package
			CookEntitiesCellsPackages.Add(CookGeneratedPackage);

			// Create a top-level asset for this package
			UEntityStreamingCellAsset* EntityStreamingCellAsset = NewObject<UEntityStreamingCellAsset>(CookGeneratedPackage, NAME_None, RF_Public);
			EntityStreamingCellAsset->Entities.Reserve(CellNode.Entities.Num());
			CookCellAssets.Add(EntityStreamingCellAsset);

			// Set node top-level entities external package
			for (const FGraphCompiler::FCellNode::FEntity& Entity : CellNode.Entities)
			{
				verse::entity* CellEntity = CastChecked<verse::entity>(Entity.Path.ResolveObject());
				CellEntity->SetExternalPackage(CookGeneratedPackage);
				CellEntity->GetOuter()->SetFlags(RF_GeneratePublicHash);
				CellEntity->RemoveFromParent();

				EntityStreamingCellAsset->Entities.Add(CellEntity);
			}
		}
	}

	return GeneratedPackages;
}

TOptional<bool> FEntityStreamingCellEntity::RequiresEmptyPackageBeforePopulate(const UPackage* Package)
{
	// Entities cells were populated in GetGenerateList()
	if (CookEntitiesCellsPackages.Contains(Package))
	{
		return false;
	}
	return TOptional<bool>();
}

bool FEntityStreamingCellEntity::PopulateGeneratedPackage(ICookPackageSplitter::FPopulateContext& PopulateContext)
{
	const ICookPackageSplitter::FGeneratedPackageForPopulate* GeneratedPackageForPopulate = PopulateContext.GetTargetGeneratedPackage();
	const FString& GeneratedPackagePath = GeneratedPackageForPopulate->RelativePath;
	UPackage* GeneratedPackage = PopulateContext.GetTargetPackage();
	check(GeneratedPackage);

	// Entities cells were populated in GetGenerateList()
	if (CookEntitiesCellsPackages.Contains(GeneratedPackage))
	{
		return true;
	}

	// Every cell package is filled in GetGenerateList(). An unknown one was re-created after a garbage collection and would be saved empty.
	UE_LOGF(LogEntityStreaming, Error, "PopulateGeneratedPackage: cell package %ls (%ls) was not filled by this splitter, its entities would be missing from the build", *GeneratedPackage->GetName(), *GeneratedPackagePath);
	return false;
}

bool FEntityStreamingCellEntity::PopulateGeneratorPackage(ICookPackageSplitter::FPopulateContext& PopulateContext)
{
	UEntityStreamingAssetUserDataEntity* EntityStreamingAssetUserData = Level->GetAssetUserDataChecked<UEntityStreamingAssetUserDataEntity>();

	// Reserve space for entity cells
	EntityStreamingAssetUserData->StreamingCells.Reserve(IGT.Num());

	// Add entity cells
	for (const FGraphCompiler::FCellNode& CellNode : IGT)
	{
		FEntityStreamingCell& EntityStreamingCell = EntityStreamingAssetUserData->StreamingCells.Add_GetRef(
		{
			.Guid = CellNode.Guid,
			.Bounds = CellNode.Bounds,
			.bIsSpatial = CellNode.bIsSpatial,
			.StreamingDistance = CellNode.StreamingDistance,
			.Assets = CellNode.Assets,
			.Dependents = CellNode.Dependents,
			.Prerequisites = CellNode.Prerequisites,
			.Filters = CellNode.Filters
		});
	}

	return true;
}

void FEntityStreamingCellEntity::Teardown(ICookPackageSplitter::ETeardown Status)
{
	CookEntitiesCellsPackages.Empty();
	CookCellAssets.Empty();
}
#endif // WITH_EDITOR

void FEntityStreamingCellEntity::AddReferencedObjects(FReferenceCollector& Collector)
{
#if WITH_EDITOR
	// Nothing else references the cell packages and assets between GetGenerateList() and their save.
	Collector.AddReferencedObjects(CookEntitiesCellsPackages);
	Collector.AddReferencedObjects(CookCellAssets);
#endif // WITH_EDITOR
}