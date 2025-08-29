// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/MegaPlantUtilities.h"

#include "MegaPlantsModule.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/Package.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"

namespace MegaPlants::Utilities
{
	void AddFoliageInstancesToActor(const Facades::FFoliageFacade& FoliageFacade, AActor* Actor,
	                                TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MegaPlants::Utilities::AddFoliageInstancesToActor());

		auto OnComponentCreated = [&Actor](UMeshComponent* InInstancedComponent)
			{
				InInstancedComponent->RegisterComponentWithWorld(Actor->GetWorld());
				InInstancedComponent->AttachToComponent(Actor->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
				Actor->AddInstanceComponent(InInstancedComponent);
			};
		
		AddFoliageInstances(FoliageFacade, Actor, FFoliageComponentCreatedCallback::CreateLambda(OnComponentCreated),OutInstancedComponentMap);
	}

	void AddFoliageInstances(const Facades::FFoliageFacade& InFoliageFacade, const UObject* InParent, FFoliageComponentCreatedCallback InCallback, TMap<FString, TObjectPtr<UMeshComponent>>& OutInstancedComponentMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MegaPlants::Utilities::AddFoliageInstances());

		int32 NumInstances = InFoliageFacade.NumFoliageEntries();

		OutInstancedComponentMap.Empty();

		if (NumInstances > 0)
		{
			for (int32 FoliageNameIndex = 0; FoliageNameIndex < InFoliageFacade.NumFoliageNames(); ++FoliageNameIndex)
			{
				FString FoliageName = InFoliageFacade.GetFoliageName(FoliageNameIndex);

				UStaticMesh* StaticFoliageMesh = LoadObject<UStaticMesh>(nullptr, *FoliageName);
				USkeletalMesh* SkeletalFoliageMesh = LoadObject<USkeletalMesh>(nullptr, *FoliageName);

				if(StaticFoliageMesh)
				{
					UInstancedStaticMeshComponent* InstancedComponent = NewObject<UInstancedStaticMeshComponent>(InParent != nullptr ? InParent->GetPackage() : GetTransientPackage(), NAME_None);
					InstancedComponent->SetStaticMesh(StaticFoliageMesh);
					OutInstancedComponentMap.Add(FoliageName, InstancedComponent);
					InCallback.ExecuteIfBound(InstancedComponent);
				}
				else if(SkeletalFoliageMesh)
				{
#if WITH_EDITORONLY_DATA
					if (!SkeletalFoliageMesh->NaniteSettings.bEnabled)
					{
						SkeletalFoliageMesh->NaniteSettings.bEnabled = true;
						SkeletalFoliageMesh->Build();
						SkeletalFoliageMesh->MarkPackageDirty();
						UE_LOG(LogMegaPlants, Warning, TEXT("Enabling Nanite for the Skeletal Mesh {%s}, its required for InstancedSkinnedMeshComponent"), *FoliageName);
					}
#else
					UE_LOG(LogMegaPlants, Warning, TEXT("Instanced Skinned Mesh component only works with nanite meshes make sure nanite is enabled for mesh {%s}"), *FoliageName);
#endif
					
					UInstancedSkinnedMeshComponent* InstancedComponent = NewObject<UInstancedSkinnedMeshComponent>(InParent != nullptr ? InParent->GetPackage() : GetTransientPackage(), NAME_None);
					InstancedComponent->SetSkinnedAssetAndUpdate(SkeletalFoliageMesh);
					OutInstancedComponentMap.Add(FoliageName, InstancedComponent);
					InCallback.ExecuteIfBound(InstancedComponent);
				}
			}

			TMap<FString, TArray<FTransform>> InstanceTransformsMap;

			for (int32 Id = 0; Id < NumInstances; Id++)
			{
				Facades::FFoliageEntryData Data = InFoliageFacade.GetFoliageEntry(Id);
				FString FoliageName = InFoliageFacade.GetFoliageName(Data.NameId);

				const FTransform Transform = InFoliageFacade.GetFoliageTransform(Id);

				InstanceTransformsMap.FindOrAdd(FoliageName).Add(Transform);
			}
		
			for(auto FoliageEntry : InstanceTransformsMap)
			{
				if (FoliageEntry.Value.Num() > 0)
				{
					if (auto InstancedComponent = OutInstancedComponentMap.Find(FoliageEntry.Key))
					{
						if(TObjectPtr<UInstancedStaticMeshComponent> StaticMeshInstancedComponent = Cast<UInstancedStaticMeshComponent>(*InstancedComponent))
						{
							StaticMeshInstancedComponent->AddInstances(FoliageEntry.Value, false);	
						}
						else if(TObjectPtr<UInstancedSkinnedMeshComponent> SkinnedInstancedComponent = Cast<UInstancedSkinnedMeshComponent>(*InstancedComponent))
						{
							TArray<int32> BankIndices;
							BankIndices.AddUninitialized(FoliageEntry.Value.Num());
							SkinnedInstancedComponent->AddInstances(FoliageEntry.Value, BankIndices, false);
						}
					}
				}
			}
		}
	}
}
