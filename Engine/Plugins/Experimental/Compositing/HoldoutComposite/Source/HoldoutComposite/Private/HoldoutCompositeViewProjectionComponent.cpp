// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutCompositeViewProjectionComponent.h"

#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HoldoutCompositeSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

#define LOCTEXT_NAMESPACE "HoldoutComposite"

UHoldoutCompositeViewProjectionComponent::UHoldoutCompositeViewProjectionComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UHoldoutCompositeViewProjectionComponent::ForceUpdate()
{
	LastViewProjectionMatrix = FMatrix::Identity;
}

void UHoldoutCompositeViewProjectionComponent::InitDefaultCamera()
{
	UCameraComponent* TargetCamera = Cast<UCameraComponent>(TargetCameraComponent.GetComponent(GetOwner()));
	
	if (!IsValid(TargetCamera))
	{
		// Find all CineCameraComponents on the same actor as this component and set the first one to be the target
		TInlineComponentArray<UCameraComponent*> CameraComponents;
		if (AActor* Owner = GetOwner())
		{
			Owner->GetComponents(CameraComponents);
		}

		if (CameraComponents.Num() > 0)
		{
			UCameraComponent* TargetComponent = CameraComponents[0];
			TargetCameraComponent.ComponentProperty = TargetComponent->GetFName();
			LastCameraComponent = TargetComponent;
		}
	}
}

void UHoldoutCompositeViewProjectionComponent::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITORONLY_DATA
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		MaterialParameterCollection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/HoldoutComposite/Materials/MPC_HoldoutComposite.MPC_HoldoutComposite"));
		MatrixParameterName = TEXT("CameraViewProjectionMatrix");
	}
#endif
}

void UHoldoutCompositeViewProjectionComponent::OnRegister()
{
	Super::OnRegister();

	InitDefaultCamera();

	/*
	* NOTE: We must (unfortunately) rely on this after-tick event to update the view matrix projection,
	* since viewport camera transform updates after ticking all world objects.
	*
	* The CompositePlane plugin updated this information on tick, but a lag becomes visible when
	* piloting the source projection camera for example.
	*/
	OnWorldPreSendAllEndOfFrameUpdatesHandle = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddUObject(this, &UHoldoutCompositeViewProjectionComponent::UpdateProjection);
}

void UHoldoutCompositeViewProjectionComponent::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	InitDefaultCamera();
}

void UHoldoutCompositeViewProjectionComponent::PostEditImport()
{
	Super::PostEditImport();

	InitDefaultCamera();
}

void UHoldoutCompositeViewProjectionComponent::PostLoad()
{
	Super::PostLoad();
}

void UHoldoutCompositeViewProjectionComponent::OnUnregister()
{
	FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(OnWorldPreSendAllEndOfFrameUpdatesHandle);

	Super::OnUnregister();
}

void UHoldoutCompositeViewProjectionComponent::UpdateProjection(UWorld* InWorld) const
{
	if (!IsValid(InWorld))
	{
		return;
	}

	if (!bIsEnabled)
	{
		return;
	}

	UMaterialParameterCollection* MPC = MaterialParameterCollection.Get();

	if (IsValid(LastCameraComponent) && IsValid(MPC))
	{
		FMinimalViewInfo DesiredView;
		FMatrix ViewMatrix, ProjectionMatrix, ViewProjectionMatrix;

		LastCameraComponent->GetCameraView(FApp::GetDeltaTime(), DesiredView);

		UGameplayStatics::GetViewProjectionMatrix(DesiredView, ViewMatrix, ProjectionMatrix, ViewProjectionMatrix);

		if (!LastViewProjectionMatrix.Equals(ViewProjectionMatrix))
		{
			int32 ParameterProjection = INDEX_NONE;
			for (int32 ParameterIndex = 0; ParameterIndex < MPC->VectorParameters.Num(); ParameterIndex++)
			{
				FName CurrentParameterName = MPC->VectorParameters[ParameterIndex].ParameterName;
				if (!CurrentParameterName.IsNone())
				{
					if (CurrentParameterName == MatrixParameterName)
					{
						ParameterProjection = ParameterIndex;
					}
				}
			}

			UMaterialParameterCollectionInstance* MaterialParameterCollectionInstance = GetWorld()->GetParameterCollectionInstance(MaterialParameterCollection);
			// Ensure there's space for 4 output vectors for the projection matrix
			if (ParameterProjection != INDEX_NONE && ParameterProjection + 4 <= MaterialParameterCollection->VectorParameters.Num())
			{
				FMatrix44f ViewProjectionMatrixf = FMatrix44f(ViewProjectionMatrix);

				// Store the vectors to the collection instance
				const FLinearColor* MatrixVectors = (const FLinearColor*)&ViewProjectionMatrixf;
				for (int32 ElementIndex = 0; ElementIndex < 4; ElementIndex++)
				{
					MaterialParameterCollectionInstance->SetVectorParameterValue(MaterialParameterCollection->VectorParameters[ParameterProjection + ElementIndex].ParameterName, MatrixVectors[ElementIndex]);
				}

				MaterialParameterCollectionInstance->UpdateRenderState(false);
			}

			LastViewProjectionMatrix = ViewProjectionMatrix;
		}
	}
}

void UHoldoutCompositeViewProjectionComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// Note: Not active currently, since we use the end-of-frame callback.
}

#if WITH_EDITOR
void UHoldoutCompositeViewProjectionComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = (PropertyChangedEvent.Property != NULL) ? PropertyChangedEvent.Property->GetFName() : NAME_None;

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, TargetCameraComponent))
	{
		LastCameraComponent = Cast<UCameraComponent>(TargetCameraComponent.GetComponent(GetOwner()));
	}

	// Force MPC updates on any property change.
	ForceUpdate();

	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

#undef LOCTEXT_NAMESPACE
