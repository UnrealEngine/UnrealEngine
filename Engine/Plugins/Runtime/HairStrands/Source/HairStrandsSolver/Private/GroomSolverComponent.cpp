// Copyright Epic Games, Inc. All Rights Reserved.

#include "GroomSolverComponent.h"
#include "GroomComponent.h"
#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerInstance.h"

namespace UE::Groom::Private
{
	FORCEINLINE void GatherViewLocations(const UWorld* LocalWorld, TArray<FVector>& ViewLocations)
	{
		if(LocalWorld)
		{
			if(LocalWorld->GetPlayerControllerIterator())
			{
				for (FConstPlayerControllerIterator Iterator = LocalWorld->GetPlayerControllerIterator(); Iterator; ++Iterator)
				{
					APlayerController* PlayerController = Iterator->Get();
					if (PlayerController && PlayerController->IsLocalPlayerController())
					{
						FVector PlayerLocation; FRotator CameraRotation;
						PlayerController->GetPlayerViewPoint(PlayerLocation, CameraRotation);
								
						ViewLocations.Add(PlayerLocation);
					}
				}
			}
			else
			{
				ViewLocations = LocalWorld->ViewLocationsRenderedLastFrame;
			}
		}
	}
}

UGroomSolverComponent::UGroomSolverComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	bTickInEditor = true;
	bAutoActivate = true;
	bSelectable = true;
	Mobility = EComponentMobility::Movable;
	bCanEverAffectNavigation = false;

	// Overlap events are expensive and not needed (at least at the moment) as we don't need to collide against other component.
	SetGenerateOverlapEvents(false);
}

#if WITH_EDITOR

void UGroomSolverComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	FName PropertyName = (PropertyChangedEvent.Property != NULL) ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UGroomSolverComponent, MeshDeformer))
	{
		SetDeformerSolver(MeshDeformer);
	}
}

#endif

void UGroomSolverComponent::OnRegister()
{
	Super::OnRegister();

	DeformerInstance = (MeshDeformer != nullptr) ? MeshDeformer->CreateInstance(this, DeformerSettings) : nullptr;
	GroomSolverProxy.DeformerInstance = DeformerInstance;
}

void UGroomSolverComponent::OnUnregister()
{
	Super::OnUnregister();
	
	DeformerInstance = nullptr;
	GroomSolverProxy.DeformerInstance = nullptr;
}

void UGroomSolverComponent::SelectSimulatedCurves(TArray<int32>& NumSimulatedCurves) const
{
	TArray<FVector> ViewLocations;
	UE::Groom::Private::GatherViewLocations(GetWorld(), ViewLocations);

	if (ViewLocations.Num() > 0)
	{
		for(const TObjectPtr<UGroomComponent>& GroomComponent : GetGroomComponents())
		{
			const FBoxSphereBounds GroomBounds = GroomComponent->CalcBounds(GroomComponent->GetComponentTransform());
						
			FVector::FReal MinDistance = FMath::Square(WORLD_MAX);
			for (const FVector& ViewLocation : ViewLocations)
			{
				MinDistance = FMath::Min(MinDistance, (GroomBounds.Origin - ViewLocation).SizeSquared());
			}
			MinDistance = FMath::Sqrt(MinDistance);

			const FVector::FReal DistanceRatio = FMath::Clamp(MinDistance / GetSolverSettings().MaxLODDistance, 0.0f, 1.0f);

			const uint32 NumGroups = GroomComponent->GetGroupCount();
			for (uint32 GroupIndex = 0; GroupIndex < NumGroups; ++GroupIndex)
			{
				if (const FHairGroupInstance* Instance = GroomComponent->GetGroupInstance(GroupIndex))
				{
					const int32 NumCurves = Instance->Guides.IsValid() ? Instance->Guides.GetData().GetNumCurves() : 0;
					NumSimulatedCurves.Add((1.0-DistanceRatio) * NumCurves);

					// Keep it for now for debugging since it is WIP
					//UE_LOG(LogTemp, Log, TEXT("Num Curves = %d Distance Ratio = %f Simulated Curves = %f | Num LODs = %d"), NumCurves, DistanceRatio, (1.0-DistanceRatio) * NumCurves, FMath::CeilLogTwo(NumCurves));
				}
			}
		}
	}
}

void UGroomSolverComponent::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if(DeformerInstance != nullptr)
	{
		MarkRenderDynamicDataDirty();
	}
}

void UGroomSolverComponent::SendRenderDynamicData_Concurrent()
{
	Super::SendRenderDynamicData_Concurrent();
	
	if (DeformerInstance != nullptr )
	{
		UMeshDeformerInstance::FEnqueueWorkDesc Desc;
		Desc.Scene = GetScene();
		Desc.OwnerName = GetFName();
		Desc.ExecutionGroup = UMeshDeformerInstance::ExecutionGroup_BeginInitViews;
		DeformerInstance->EnqueueWork(Desc);
	}
}

void UGroomSolverComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	if (DeformerInstance)
	{
		DeformerInstance->AllocateResources();
	}
	
	Super::CreateRenderState_Concurrent(Context);
}

void UGroomSolverComponent::DestroyRenderState_Concurrent()
{
	Super::DestroyRenderState_Concurrent();

	if (DeformerInstance)
	{
		DeformerInstance->ReleaseResources();
	}
}

void UGroomSolverComponent::AddGroomComponent(UGroomComponent* GroomPhysicsComponent)
{
	GroomComponents.Add(GroomPhysicsComponent);
	GroomPhysicsComponent->SetGroomSolver(this);
}

void UGroomSolverComponent::RemoveGroomComponent(UGroomComponent* GroomPhysicsComponent)
{
	GroomComponents.Remove(GroomPhysicsComponent);
	GroomPhysicsComponent->SetGroomSolver(nullptr);
}

void UGroomSolverComponent::ResetGroomComponents()
{
	for(UGroomComponent* GroomPhysicsComponent : GroomComponents)
	{
		GroomPhysicsComponent->SetGroomSolver(nullptr);
	}
	GroomComponents.Reset();
}

void UGroomSolverComponent::SetDeformerSolver(UMeshDeformer* DeformerSolver)
{
	MeshDeformer = DeformerSolver;
	if(MeshDeformer && !IsBeingDestroyed())
	{
		DeformerSettings = MeshDeformer->CreateSettingsInstance(this);
        DeformerInstance = MeshDeformer->CreateInstance(this, DeformerSettings);
		GroomSolverProxy.DeformerInstance = DeformerInstance;
	}
	else
	{
		DeformerSettings = nullptr;
		DeformerInstance = nullptr;
		GroomSolverProxy.DeformerInstance =  nullptr;
	}
	MarkRenderDynamicDataDirty();
}


