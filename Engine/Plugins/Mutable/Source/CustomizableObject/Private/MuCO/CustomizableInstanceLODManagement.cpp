// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCO/CustomizableInstanceLODManagement.h"

#include "MuCO/CustomizableObjectInstanceUsagePrivate.h"
#include "Camera/CameraActor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCO/UnrealPortabilityHelpers.h"
#include "MuCO/CustomizableObjectInstanceUsage.h"
#include "UObject/UObjectIterator.h"
#include "Components/SkeletalMeshComponent.h"
#include "MuCO/CustomizableObjectInstancePrivate.h"
#include "MuCO/CustomizableObjectPrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableInstanceLODManagement)

#if WITH_EDITOR
#include "LevelEditorViewport.h"
#endif

static TAutoConsoleVariable<bool> CVarOnlyUpdateCloseCustomizableObjects(
	TEXT("b.OnlyUpdateCloseCustomizableObjects"),
	false,
	TEXT("If true, only CustomizableObjects within a predefined distance to the view centers will be generated"),
	ECVF_Scalability);


#if WITH_EDITOR
void UCustomizableInstanceLODManagementBase::EditorUpdateComponent(UCustomizableObjectInstanceUsage* InstanceUsage)
{
}
#endif

const TSet<UCustomizableObjectInstanceUsage*>& UCustomizableInstanceLODManagementBase::GetCustomizableObjectInstanceUsages() const
{
	UCustomizableObjectSystem* CustomizableObjectSystem = UCustomizableObjectSystem::GetInstance();
	return CustomizableObjectSystem->GetPrivate()->GetCustomizableObjectInstanceUsages();
}

UCustomizableInstanceLODManagement::UCustomizableInstanceLODManagement() : UCustomizableInstanceLODManagementBase()
{
	CloseCustomizableObjectsDist = 2000.f;
}


UCustomizableInstanceLODManagement::~UCustomizableInstanceLODManagement()
{

}

// Used to manually update distances used in "OnlyUpdateCloseCustomizableObjects" system. If OnlyForInstance is null, all instances have their distance updated
// ViewCenter is the origin where the distances will be measured from.
static void UpdatePawnToInstancesDistances(
	const TSet<UCustomizableObjectInstanceUsage*>& CustomizableObjectInstanceUsages,
	const UCustomizableObjectInstance* OnlyForInstance,
	const TWeakObjectPtr<const AActor> ViewCenter)
{
	for (UCustomizableObjectInstanceUsage* CustomizableObjectInstanceUsage : CustomizableObjectInstanceUsages)
	{
		if (IsValid(CustomizableObjectInstanceUsage))
		{
#if WITH_EDITOR
			if (CustomizableObjectInstanceUsage->GetPrivate()->IsNetMode(NM_DedicatedServer))
			{
				continue;
			}
#endif

			if (OnlyForInstance == nullptr || CustomizableObjectInstanceUsage->GetCustomizableObjectInstance() == OnlyForInstance)
			{
				CustomizableObjectInstanceUsage->GetPrivate()->UpdateDistFromComponentToPlayer(ViewCenter.IsValid() ? ViewCenter.Get() : nullptr, OnlyForInstance != nullptr);
			}
		}
	}
}

#if WITH_EDITOR
// Used to manually update instances in the level editor
static void UpdateCameraToInstancesDistance(
	const TSet<UCustomizableObjectInstanceUsage*>& CustomizableObjectInstanceUsages,
	const FVector& CameraPosition)
{
	for (UCustomizableObjectInstanceUsage* CustomizableObjectInstanceUsage : CustomizableObjectInstanceUsages)
	{
		if (IsValid(CustomizableObjectInstanceUsage))
		{
#if WITH_EDITOR
			if (CustomizableObjectInstanceUsage->GetPrivate()->IsNetMode(NM_DedicatedServer))
			{
				continue;
			}
#endif
			if (!CustomizableObjectInstanceUsage->IsTemplate())
			{
				CustomizableObjectInstanceUsage->GetPrivate()->UpdateDistFromComponentToLevelEditorCamera(CameraPosition);
			}
		}
	}
}
#endif


void UCustomizableInstanceLODManagement::UpdateInstanceDistsAndLODs(FMutableInstanceUpdateMap& InOutRequestedUpdates)
{
	const TSet<UCustomizableObjectInstanceUsage*>& LocalCustomizableObjectInstanceUsages = GetCustomizableObjectInstanceUsages();
	if (LocalCustomizableObjectInstanceUsages.IsEmpty())
	{
		return;
	}

	if (IsOnlyUpdateCloseCustomizableObjectsEnabled() && IsOnlyGenerateRequestedLODLevelsEnabled())
	{
		if (ViewCenters.Num() == 0) // Just use the first pawn
		{
			UCustomizableObjectInstanceUsage* FirstCustomizableObjectInstanceUsage = nullptr;

	#if WITH_EDITOR
			bool bLevelEditorInstancesUpdated = false;
	#endif

			for (const UCustomizableObjectInstanceUsage* CustomizableObjectInstanceUsage : LocalCustomizableObjectInstanceUsages)
			{
#if WITH_EDITOR
				if (IsValid(CustomizableObjectInstanceUsage) && CustomizableObjectInstanceUsage->GetPrivate()->IsNetMode(NM_DedicatedServer))
				{
					continue;
				}
#endif
				if (!IsValid(CustomizableObjectInstanceUsage))
				{
					continue;
				}

				USkeletalMeshComponent* Parent = Cast<USkeletalMeshComponent>(CustomizableObjectInstanceUsage->GetAttachParent());

				if (!CustomizableObjectInstanceUsage->IsTemplate())
				{
					UWorld* LocalWorld = Parent ? Parent->GetWorld() : nullptr;
					APlayerController* Controller = LocalWorld ? LocalWorld->GetFirstPlayerController() : nullptr;
					TWeakObjectPtr<const AActor> ViewCenter = Controller ? TWeakObjectPtr<const AActor>(Controller->GetPawn()) : nullptr;

					if (ViewCenter.IsValid())
					{
						UpdatePawnToInstancesDistances(LocalCustomizableObjectInstanceUsages, nullptr, ViewCenter);
						break;
					}

	#if WITH_EDITOR
					else if (Parent && Parent->GetWorld())
					{
						EWorldType::Type WorldType = Parent->GetWorld()->WorldType;
					
						// Level Editor Instances (non PIE)
						if (!bLevelEditorInstancesUpdated && WorldType == EWorldType::Editor)
						{
							for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
							{
								if (LevelVC && LevelVC->IsPerspective())
								{
									UpdateCameraToInstancesDistance(LocalCustomizableObjectInstanceUsages, LevelVC->GetViewLocation());
									bLevelEditorInstancesUpdated = true;
									break;
								}
							}
						}
					}
	#endif // WITH_EDITOR

				}
			}
		}
		else
		{
			for (const TWeakObjectPtr<const AActor> ViewCenter : ViewCenters)
			{
				if (ViewCenter.IsValid())
				{
					UpdatePawnToInstancesDistances(LocalCustomizableObjectInstanceUsages, nullptr, ViewCenter);
				}
			}
		}
	}

	if (IsOnlyGenerateRequestedLODLevelsEnabled())
	{
		struct FLODTracker
		{
			TMap<FName, uint8> MinLOD;

			bool bInitialized = false;
			TMap<FName, uint8> RequestedLODPerComponent;
		};

		TMap<TObjectPtr<UCustomizableObjectInstance>, FLODTracker> InstancesMinLOD;
		InstancesMinLOD.Reserve(100);

		for (UCustomizableObjectInstanceUsage* CustomizableObjectInstanceUsage : LocalCustomizableObjectInstanceUsages)
		{
#if WITH_EDITOR
			if (IsValid(CustomizableObjectInstanceUsage) && CustomizableObjectInstanceUsage->GetPrivate()->IsNetMode(NM_DedicatedServer))
			{
				continue;
			}
#endif

			if (IsValid(CustomizableObjectInstanceUsage) && !CustomizableObjectInstanceUsage->IsTemplate())
			{
				UCustomizableObjectInstance* COI = CustomizableObjectInstanceUsage->GetCustomizableObjectInstance();
				if (!COI || !COI->GetCustomizableObject())
				{
					continue;
				}

				USkeletalMeshComponent* Parent = Cast<USkeletalMeshComponent>(CustomizableObjectInstanceUsage->GetAttachParent());

#if WITH_EDITOR

				EWorldType::Type WorldType = EWorldType::Type::None;

				UWorld* World = Parent ? Parent->GetWorld() : nullptr;
				if (World)
				{
					WorldType = World->WorldType;
				}

				// Blueprint instances and CO Editors
				
				const USceneComponent* const AttachParentComponent = CustomizableObjectInstanceUsage->GetAttachParent();
				bool bAttachParentActor = AttachParentComponent ? AttachParentComponent->GetOwner()!=nullptr : false;

				if (WorldType == EWorldType::EditorPreview || (!World && !bAttachParentActor))
				{
					continue;
				}

				// Skip if world type is EditorPreview, GamePreview, etc...
				if (WorldType == EWorldType::GamePreview || WorldType == EWorldType::GameRPC || WorldType == EWorldType::Inactive)
				{
					continue;
				}
#endif // WITH_EDITOR

				FLODTracker& LODTracker = InstancesMinLOD.FindOrAdd(COI);

				if (!LODTracker.bInitialized)
				{
					const UCustomizableObject* CO = COI->GetCustomizableObject();

					for (int32 ComponentIndex = 0; ComponentIndex < CO->GetComponentCount(); ++ComponentIndex)
					{
						LODTracker.RequestedLODPerComponent.Add(CO->GetComponentName(ComponentIndex), MAX_uint8);
					}

					LODTracker.bInitialized = true;
				}

				if (Parent)
				{
					COI->SetIsBeingUsedByComponentInPlay(true);

					const FName& ComponentName = CustomizableObjectInstanceUsage->GetComponentName();

#if WITH_EDITOR
					// If the instance is generated but the component doesn't have a mesh, set it.
					// Can happen when duplicating instances in the editor.
					const USkeletalMesh* SkeletalMesh = COI->GetComponentMeshSkeletalMesh(ComponentName);
					if (SkeletalMesh && !Parent->GetSkeletalMeshAsset())
					{
						// As the instance is already generated, this will be very fast and just set the mesh and call the delegates
						COI->UpdateSkeletalMeshAsync();
					}
#endif

					// If it's the local player set max priority
					const USceneComponent* const AttachParentParentComponent = Parent->GetAttachParent();
					AActor* ParentParentActor = AttachParentParentComponent ? AttachParentParentComponent->GetOwner() : nullptr;

					const APawn* Pawn = Cast<APawn>(ParentParentActor);
					if (Pawn && Pawn->IsPlayerControlled())
					{
						COI->SetMinSquareDistToPlayer(-1.f);
					}

					// Use the component minLOD to set the minimum LOD to generate
					uint8& MinLOD = LODTracker.MinLOD.FindOrAdd(ComponentName, UINT8_MAX);
					MinLOD = FMath::Min(MinLOD, static_cast<uint8>(Parent->bOverrideMinLod ? Parent->MinLodModel : 0));

					// If the parent component have a SkeletalMesh use the RequestedLODLevel of the component as reference to know which LODs mutable should generate.
					if (UE_MUTABLE_GETSKELETALMESHASSET(Parent) && LODTracker.RequestedLODPerComponent.Contains(ComponentName))
					{
						uint8& RequestedLOD = LODTracker.RequestedLODPerComponent[ComponentName];
						RequestedLOD = FMath::Min((int32)RequestedLOD, Parent->GetPredictedLODLevel());
					}
				}
			}
		}

		for (TPair<TObjectPtr<UCustomizableObjectInstance>, FLODTracker>& It : InstancesMinLOD)
		{
			if (IsValidChecked(It.Key) && It.Key->GetPrivate())
			{
				const UCustomizableObject* CustomizableObject = It.Key->GetCustomizableObject();
				if (!CustomizableObject || CustomizableObject->GetPrivate()->IsLocked())
				{
					continue;
				}

				if (IsOnlyUpdateCloseCustomizableObjectsEnabled() && (It.Key->GetMinSquareDistToPlayer() > FMath::Square(CloseCustomizableObjectsDist) || !It.Key->GetPrivate()->NearestToActor.IsValid()))
				{
					continue;
				}

				It.Key->SetRequestedLODs(It.Value.MinLOD, It.Value.RequestedLODPerComponent, InOutRequestedUpdates);
			}
		}
	}
}


void UCustomizableInstanceLODManagement::SetNumberOfPriorityUpdateInstances(int32 InNumPriorityUpdateInstances)
{
	NumPriorityUpdateInstances = InNumPriorityUpdateInstances;
}


int32 UCustomizableInstanceLODManagement::GetNumberOfPriorityUpdateInstances() const
{
	return NumPriorityUpdateInstances;
}


void UCustomizableInstanceLODManagement::SetCustomizableObjectsUpdateDistance(float Distance)
{
	CloseCustomizableObjectsDist = Distance;
}


float UCustomizableInstanceLODManagement::GetOnlyUpdateCloseCustomizableObjectsDist() const
{
	return CloseCustomizableObjectsDist;
}


bool UCustomizableInstanceLODManagement::IsOnlyUpdateCloseCustomizableObjectsEnabled() const
{
	return CVarOnlyUpdateCloseCustomizableObjects.GetValueOnGameThread();
}
