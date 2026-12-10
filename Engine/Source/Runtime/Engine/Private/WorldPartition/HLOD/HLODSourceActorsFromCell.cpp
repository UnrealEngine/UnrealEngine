// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldPartition/HLOD/HLODSourceActorsFromCell.h"

#if WITH_EDITOR
#include "WorldPartition/HLOD/HLODActor.h"
#include "WorldPartition/HLOD/HLODHashBuilder.h"
#include "Serialization/ArchiveCrc32.h"
#include "WorldPartition/WorldPartitionLevelStreamingDynamic.h"

#include "EngineUtils.h"
#include "UObject/Linker.h"
#include "UObject/StrongObjectPtr.h"
#include "WorldPartition/ContentBundle/ContentBundlePaths.h"
#include "WorldPartition/DataLayer/ExternalDataLayerHelper.h"

#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(HLODSourceActorsFromCell)

UWorldPartitionHLODSourceActorsFromCell::UWorldPartitionHLODSourceActorsFromCell(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

#if WITH_EDITOR

bool UWorldPartitionHLODSourceActorsFromCell::LoadSourceActors(bool& bOutDirty, UWorld* TargetWorld) const
{
	UPackage::WaitForAsyncFileWrites();

	bOutDirty = false;
	DirtyDuplicateActorsToOriginalGuids.Reset();
	AWorldPartitionHLOD* HLODActor = CastChecked<AWorldPartitionHLOD>(GetOuter());
	UWorld* SourceWorld = HLODActor->GetWorld();

	FLinkerInstancingContext InstancingContext;
	InstancingContext.AddTag(ULevel::DontLoadExternalObjectsTag);
	InstancingContext.AddTag(ULevel::DontLoadExternalFoldersTag);

	// Don't do SoftObjectPath remapping for PersistentLevel actors because references can end up in different cells
	InstancingContext.SetSoftObjectPathRemappingEnabled(false);

	const FName SourcePackageName = SourceWorld->GetPackage()->GetFName();

	// Stage into an in-memory world, otherwise the loader pulls the source map into the target package
	const FName StagingPackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/HLODSourceActors"));
	UPackage* StagingPackage = CreatePackage(*StagingPackageName.ToString());
	StagingPackage->SetPackageFlags(PKG_NewlyCreated);

	const UWorld::InitializationValues InitializationValues = FWorldPartitionLevelHelper::GetWorldInitializationValues();
	TStrongObjectPtr<UWorld> StagingWorld(UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/false, SourceWorld->GetFName(), StagingPackage, /*bAddToRoot=*/false, SourceWorld->GetShaderPlatform(), &InitializationValues, /*bInSkipInitWorld=*/true));
	StagingPackage->MarkAsFullyLoaded();

	// Source actors drop their data layers on load unless their level is partitioned
	StagingWorld->PersistentLevel->bIsPartitioned = SourceWorld->PersistentLevel->bIsPartitioned;

	InstancingContext.AddPackageMapping(SourcePackageName, StagingPackageName);

	for (const FWorldPartitionRuntimeCellObjectMapping& CellObjectMapping : Actors)
	{
		if (ContentBundlePaths::IsAContentBundlePath(CellObjectMapping.ContainerPackage.ToString()) ||
			FExternalDataLayerHelper::IsExternalDataLayerPath(CellObjectMapping.ContainerPackage.ToString()))
		{
			check(CellObjectMapping.ContainerPackage != CellObjectMapping.WorldPackage);
			bool bIsContainerPackageAlreadyRemapped = InstancingContext.RemapPackage(CellObjectMapping.ContainerPackage) != CellObjectMapping.ContainerPackage;
			if (!bIsContainerPackageAlreadyRemapped)
			{
				InstancingContext.AddPackageMapping(CellObjectMapping.ContainerPackage, StagingPackageName);
			}
		}
	}

	TArray<FWorldPartitionRuntimeCellObjectMapping> ActorsCopy = Actors;

	// Find dirty source HLOD actors and duplicate them instead of loading them from disk
	TArray<AActor*> DirtySourceActors;
	for (TActorIterator<AWorldPartitionHLOD> It(SourceWorld); It; ++It)
	{
		AActor* SourceActor = *It;
		if (UPackage* SourceActorPackage = SourceActor->GetPackage())
		{
			if (SourceActorPackage->IsDirty())
			{
				int32 Index = ActorsCopy.IndexOfByPredicate([UnsavedActorGuid = SourceActor->GetActorInstanceGuid()](FWorldPartitionRuntimeCellObjectMapping Actor)
				{
					return UnsavedActorGuid == Actor.ActorInstanceGuid;
				});

				if (Index != INDEX_NONE)
				{
					DirtySourceActors.Add(SourceActor);
					ActorsCopy.RemoveAtSwap(Index);
				}
			}
		}
	}

	if (DirtySourceActors.Num())
	{
		UActorContainer* ActorContainer = NewObject<UActorContainer>(SourceWorld->PersistentLevel);

		for (AActor* DirtySourceActor : DirtySourceActors)
		{
			DirtySourceActor->UObject::Rename(nullptr, ActorContainer, REN_DoNotDirty);
			ActorContainer->Actors.Add(DirtySourceActor->GetFName(), DirtySourceActor);
		}

		FObjectDuplicationParameters Parameters(ActorContainer, TargetWorld->PersistentLevel);
		Parameters.DestClass = ActorContainer->GetClass();
		Parameters.FlagMask = RF_AllFlags & ~(RF_MarkAsRootSet | RF_MarkAsNative | RF_HasExternalPackage);
		Parameters.InternalFlagMask = EInternalObjectFlags_AllFlags;
		Parameters.DuplicationSeed.Add(SourceWorld->PersistentLevel, TargetWorld->PersistentLevel);

		UActorContainer* ActorContainerDup = (UActorContainer*)StaticDuplicateObjectEx(Parameters);
		check(ActorContainerDup);

		for (AActor* OriginalActor : DirtySourceActors)
		{
			if (TObjectPtr<AActor>* DuplicateActorPtr = ActorContainerDup->Actors.Find(OriginalActor->GetFName()))
			{
				DirtyDuplicateActorsToOriginalGuids.Add(*DuplicateActorPtr, OriginalActor->GetActorInstanceGuid());
				if (AWorldPartitionHLOD* DuplicatedHLODActor = Cast<AWorldPartitionHLOD>(DuplicateActorPtr->Get()))
				{
					DuplicatedHLODActor->SetVisibility(true);
				}
			}
		}
		
		for (TPair<FName, AActor*> Pair : ActorContainerDup->Actors)
		{
			if (AActor* DuplicatedActor = Pair.Value)
			{
				DuplicatedActor->Rename(nullptr, TargetWorld->PersistentLevel, REN_DoNotDirty);
			}
		}

		for (AActor* DirtySourceActor : DirtySourceActors)
		{
			DirtySourceActor->UObject::Rename(nullptr, SourceWorld->PersistentLevel, REN_DoNotDirty);
		}

		ActorContainer->MarkAsGarbage();
		ActorContainerDup->MarkAsGarbage();
	}

	FWorldPartitionLevelHelper::FPackageReferencer PackageReferencer;
	FWorldPartitionLevelHelper::FLoadActorsParams Params = FWorldPartitionLevelHelper::FLoadActorsParams()
		.SetOuterWorld(TargetWorld)
		.SetDestLevel(nullptr)
		.SetActorPackages(ActorsCopy)
		.SetPackageReferencer(&PackageReferencer)
		.SetCompletionCallback([&bOutDirty](bool bSucceeded) { bOutDirty = !bSucceeded; })
		.SetLoadAsync(false)
		.SetInstancingContext(MoveTemp(InstancingContext))
		.SetSilenceLoadFailures(true);

	if (FWorldPartitionLevelHelper::LoadActors(MoveTemp(Params)))
	{
		TSet<UPackage*> LevelPackagesMadeTransient;
		TArray<UObject*> ActorsToResetLoaders;
		ActorsToResetLoaders.Reserve(ActorsCopy.Num());
		for (const FWorldPartitionRuntimeCellObjectMapping& ActorMapping : ActorsCopy)
		{
			AActor* Actor = FindObject<AActor>(nullptr, *ActorMapping.LoadedPath.ToString());
			if (Actor)
			{
				ActorsToResetLoaders.Add(Actor);

				// Child HLOD actors may have been saved while hidden by the editor HLOD visualization, which
				// writes the persistent visible flag of their components. Restore visibility so their components
				// pass the IsHLODRelevant() checks, as is already done for dirty duplicates above.
				if (AWorldPartitionHLOD* SourceHLODActor = Cast<AWorldPartitionHLOD>(Actor))
				{
					SourceHLODActor->SetVisibility(true);
				}

				// Mark levels' packages as transient, so that they don't get dirtied during MoveExternalActorsToLevel
				if (ULevel* ActorLevel = Actor->GetLevel())
				{
					if (UPackage* ActorLevelPackage = ActorLevel->GetPackage())
					{
						if (IsValid(ActorLevelPackage) && !ActorLevelPackage->HasAnyFlags(RF_Transient))
						{
							ActorLevelPackage->SetFlags(RF_Transient);
							LevelPackagesMadeTransient.Add(ActorLevelPackage);
						}
					}
				}
			}
		}
		ResetLoaders(ActorsToResetLoaders);
	
		TArray<UPackage*> ModifiedPackages;
		FWorldPartitionLevelHelper::MoveExternalActorsToLevel(ActorsCopy, TargetWorld->PersistentLevel, ModifiedPackages);

		for (UPackage* Package : LevelPackagesMadeTransient)
		{
			Package->ClearFlags(RF_Transient);
		}

		return true;
	}

	return false;
}

uint32 UWorldPartitionHLODSourceActorsFromCell::GetSourceActorsHash(const TArray<FWorldPartitionRuntimeCellObjectMapping>& InSourceActors)
{
	TArray<FWorldPartitionRuntimeCellObjectMapping>& MutableSourceActors(const_cast<TArray<FWorldPartitionRuntimeCellObjectMapping>&>(InSourceActors));

	FArchiveCrc32 Ar;
	for (FWorldPartitionRuntimeCellObjectMapping& Mapping : MutableSourceActors)
	{
		Ar << Mapping;
	}
	
	return Ar.GetCrc();
}

bool UWorldPartitionHLODSourceActorsFromCell::IsHLODRelevant(AActor* InActor) const
{
	check(InActor);
	const FGuid* OverrideGuid = DirtyDuplicateActorsToOriginalGuids.Find(InActor);
	const FGuid& ActorInstanceGuid = OverrideGuid ? *OverrideGuid : InActor->GetActorInstanceGuid();
	const FWorldPartitionRuntimeCellObjectMapping* Mapping = Actors.FindByPredicate([&ActorInstanceGuid](const FWorldPartitionRuntimeCellObjectMapping& Actor)
	{
		return Actor.ActorInstanceGuid == ActorInstanceGuid;
	});

	// Relevancy overrides resolved during the HLOD setup step (ex: from actor descriptor mutators) win over the actor's own state
	if (Mapping && Mapping->HLODRelevancyOverride != EWorldPartitionHLODRelevancyOverride::None)
	{
		return Mapping->HLODRelevancyOverride == EWorldPartitionHLODRelevancyOverride::ForcedRelevant;
	}

	// Everything else follows the actor's current state: source actors modified since the last setup, actors only
	// loaded as references of the source actors and actors spawned at load time (ex: child actors)
	return InActor->IsHLODRelevant();
}

void UWorldPartitionHLODSourceActorsFromCell::ComputeHLODHash(FHLODHashBuilder& InHashBuilder) const
{
	Super::ComputeHLODHash(InHashBuilder);

	// Source Actors
	uint32 SourceActorsHash = GetSourceActorsHash(Actors);
	InHashBuilder.HashField(SourceActorsHash, TEXT("SourceActorsHash"));
}

void UWorldPartitionHLODSourceActorsFromCell::SetActors(const TArray<FWorldPartitionRuntimeCellObjectMapping>&& InSourceActors)
{
	Actors = InSourceActors;
}

const TArray<FWorldPartitionRuntimeCellObjectMapping>& UWorldPartitionHLODSourceActorsFromCell::GetActors() const
{
	return Actors;
}

#endif // #if WITH_EDITOR
