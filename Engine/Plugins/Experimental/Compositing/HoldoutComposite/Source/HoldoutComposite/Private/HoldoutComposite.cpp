// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutComposite.h"
#include "HoldoutCompositeSubsystem.h"
#include "HoldoutCompositeModule.h"
#include "HoldoutCompositeSettings.h"

#include "Components/PrimitiveComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Texture.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(HoldoutComposite)

DECLARE_CYCLE_STAT(TEXT("HoldoutComp - Actor Tick"), STAT_HoldoutComposite_Actor_Tick, STATGROUP_HoldoutComposite);
DECLARE_CYCLE_STAT(TEXT("HoldoutComp - Actor EndOfFrame Update"), STAT_HoldoutComposite_Actor_EndOfFrameUpdate, STATGROUP_HoldoutComposite);

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			TArray<UPrimitiveComponent*> GetPrimitives(TArrayView<TObjectPtr<AActor>> InActors)
			{
				TArray<UPrimitiveComponent*> OutPrimitiveComponents;

				const UHoldoutCompositePluginSettings* Settings = GetDefault<UHoldoutCompositePluginSettings>();
				check(Settings);

				for (const TObjectPtr<AActor>& Actor : InActors)
				{
					TInlineComponentArray<UPrimitiveComponent*> PrimComponents(Actor);

					for (UPrimitiveComponent* PrimitiveComponent : PrimComponents)
					{
						if (Settings->IsAllowedPrimitiveClass(PrimitiveComponent))
						{
							OutPrimitiveComponents.Add(PrimitiveComponent);
						}
					}
				}

				return OutPrimitiveComponents;
			}
		}
	}
}

AHoldoutComposite::AHoldoutComposite(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	if (UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick)
	{
		PrimaryActorTick.bCanEverTick = true;
		PrimaryActorTick.bTickEvenWhenPaused = true;
		PrimaryActorTick.TickGroup = TG_PostUpdateWork;

		PrimaryActorTick.bStartWithTickEnabled = true;
		bAllowTickBeforeBeginPlay = true;
	}

	SetActorEnableCollision(false);
}

AHoldoutComposite::~AHoldoutComposite() = default;

void AHoldoutComposite::PostActorCreated()
{
	Super::PostActorCreated();

#if WITH_EDITOR
	int32 HoldoutCompositeCount = 0;
	for (TObjectIterator<AHoldoutComposite> It; It; ++It)
	{
		HoldoutCompositeCount++;
	}

	if (HoldoutCompositeCount > 1)
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Red, TEXT("No more than one holdout composite actor is allowed."));
		}

		UE_LOG(LogHoldoutComposite, Error, TEXT("No more than one holdout composite actor is allowed, disabling. Please remove."));
		bIsEnabled = false;
	}
#endif // WITH_EDITOR
}

void AHoldoutComposite::PostRegisterAllComponents()
{
	using namespace UE::HoldoutComposite::Private;

	Super::PostRegisterAllComponents();

	if (IsActive())
	{
		ApplyAllState();
	}

	/*
	* NOTE: We must (unfortunately) rely on this after-tick event to update the view matrix projection,
	* since viewport camera transform updates after ticking all world objects.
	*
	* The CompositePlane plugin updated this information on tick, but a lag becomes visible when
	* piloting the source projection camera for example.
	*/
	OnWorldPreSendAllEndOfFrameUpdatesHandle = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddUObject(this, &AHoldoutComposite::EndOfFrameUpdate);

}

void AHoldoutComposite::PostUnregisterAllComponents()
{
	using namespace UE::HoldoutComposite::Private;

	FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(OnWorldPreSendAllEndOfFrameUpdatesHandle);

	RemoveAllState();

	Super::PostUnregisterAllComponents();
}

void AHoldoutComposite::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	SCOPE_CYCLE_COUNTER(STAT_HoldoutComposite_Actor_Tick);

	if (IsActive() && UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick)
	{
		UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());

		if (ensureMsgf(IsValid(Subsystem), TEXT("Unexpected invalid holdout composite subsystem.")))
		{
			Subsystem->RegisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));
		}
	}
}

void AHoldoutComposite::EndOfFrameUpdate(UWorld* InWorld)
{
	SCOPE_CYCLE_COUNTER(STAT_HoldoutComposite_Actor_EndOfFrameUpdate);

	if (!IsActive())
	{
		return;
	}

	// Only update materials once per frame
	if (PreviousFrameCounter == GFrameCounter)
	{
		return;
	}
	else
	{
		PreviousFrameCounter = GFrameCounter;
	}

	if (bCompositeTextureProjection)
	{
		bool bUpdateViewProjection = false;

		FMinimalViewInfo DesiredView;
		FMatrix ViewMatrix, ProjectionMatrix, ViewProjectionMatrix;

		TStrongObjectPtr<ACameraActor> CameraActor = ProjectionCamera.Pin();
		if (CameraActor.IsValid())
		{
			if (UCameraComponent* CameraComponent = CameraActor->GetCameraComponent())
			{
				CameraComponent->GetCameraView(FApp::GetDeltaTime(), DesiredView);

				UGameplayStatics::GetViewProjectionMatrix(DesiredView, ViewMatrix, ProjectionMatrix, ViewProjectionMatrix);
				bUpdateViewProjection = true;
			}
		}
		else if (const APlayerController* PlayerController = GetWorld()->GetFirstPlayerController())
		{
			if (AActor* ViewTarget = PlayerController->GetViewTarget())
			{
				UGameplayStatics::CalculateViewProjectionMatricesFromViewTarget(ViewTarget, ViewMatrix, ProjectionMatrix, ViewProjectionMatrix);
				bUpdateViewProjection = true;
			}
		}
#if WITH_EDITOR
		else if (GCurrentLevelEditingViewportClient)
		{
			if (UCameraComponent* CameraComponent = GCurrentLevelEditingViewportClient->GetCameraComponentForView())
			{
				CameraComponent->GetCameraView(FApp::GetDeltaTime(), DesiredView);

				UGameplayStatics::GetViewProjectionMatrix(DesiredView, ViewMatrix, ProjectionMatrix, ViewProjectionMatrix);
				bUpdateViewProjection = true;
			}
			else
			{
				static FSceneViewFamily::ConstructionValues CVS(nullptr, nullptr, FEngineShowFlags(EShowFlagInitMode::ESFIM_Game));
				CVS.SetTime(FGameTime::GetTimeSinceAppStart());

				FSceneViewFamilyContext ViewFamily(CVS);
				FSceneView* View = GCurrentLevelEditingViewportClient->CalcSceneView(&ViewFamily);

				ViewProjectionMatrix = View->ViewMatrices.GetViewProjectionMatrix();
				bUpdateViewProjection = true;
			}
		}
#endif

#if 0
		if (CachedViewProjectionMatrix.Equals(ViewProjectionMatrix, UE_SMALL_NUMBER))
		{
			bUpdateViewProjection = false;
		}
#endif

		if (bUpdateViewProjection)
		{
			SetMaterialParameterOnCompositeMeshes(
				[this, &ViewProjectionMatrix](UMaterialInstanceDynamic* MID)
				{
					const FVector4 XPlane{ ViewProjectionMatrix.M[0][0], ViewProjectionMatrix.M[0][1], ViewProjectionMatrix.M[0][2], ViewProjectionMatrix.M[0][3] };
					const FVector4 YPlane{ ViewProjectionMatrix.M[1][0], ViewProjectionMatrix.M[1][1], ViewProjectionMatrix.M[1][2], ViewProjectionMatrix.M[1][3] };
					const FVector4 ZPlane{ ViewProjectionMatrix.M[2][0], ViewProjectionMatrix.M[2][1], ViewProjectionMatrix.M[2][2], ViewProjectionMatrix.M[2][3] };
					const FVector4 WPlane{ ViewProjectionMatrix.M[3][0], ViewProjectionMatrix.M[3][1], ViewProjectionMatrix.M[3][2], ViewProjectionMatrix.M[3][3] };

					MID->SetVectorParameterValue(TEXT("XPlane"), XPlane);
					MID->SetVectorParameterValue(TEXT("YPlane"), YPlane);
					MID->SetVectorParameterValue(TEXT("ZPlane"), ZPlane);
					MID->SetVectorParameterValue(TEXT("WPlane"), WPlane);

					// Also continuously update the composite texture, in case of user changes on composite meshes.
					// TODO: Could be improved by only updating parameter upon dirty primitive deletages?
					MID->SetTextureParameterValue(TEXT("CompositeTexture"), CompositeTexture.Get());
				}
			);

			CachedViewProjectionMatrix = ViewProjectionMatrix;
		}
	}
}

void AHoldoutComposite::BeginDestroy()
{
	Super::BeginDestroy();
}

#if WITH_EDITOR
void AHoldoutComposite::PreEditChange(FProperty* PropertyThatWillChange)
{
	Super::PreEditChange(PropertyThatWillChange);
}

void AHoldoutComposite::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void AHoldoutComposite::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	Super::SetIsTemporarilyHiddenInEditor(bIsHidden);

	if (IsTemporarilyHiddenInEditor())
	{
		RemoveAllState();
	}
	else if(IsActive())
	{
		ApplyAllState();
	}
}
bool AHoldoutComposite::ShouldTickIfViewportsOnly() const
{
	return UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick ? true : Super::ShouldTickIfViewportsOnly();
}
#endif

bool AHoldoutComposite::IsEnabled() const
{
	return bIsEnabled;
}

void AHoldoutComposite::SetEnabled(bool bInEnabled)
{
	bIsEnabled = bInEnabled;

	if (IsActive())
	{
		ApplyAllState();
	}
	else
	{
		RemoveAllState();
	}
}

UTexture* AHoldoutComposite::GetCompositeTexture() const
{
	return CompositeTexture.Get();
}

void AHoldoutComposite::SetCompositeTexture(UTexture* InCompositeTexture)
{
	if (CompositeTexture != InCompositeTexture)
	{
		CompositeTexture = InCompositeTexture;

		if (IsActive())
		{
			ApplyAllState();
		}
	}
}

void AHoldoutComposite::SetEnableOverrideSettings(bool InEnable)
{
	if (bEnableOverrideSettings != InEnable)
	{
		bEnableOverrideSettings = InEnable;

		UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());

		if (ensureMsgf(IsValid(Subsystem), TEXT("Unexpected invalid holdout composite subsystem.")))
		{
			if (bEnableOverrideSettings)
			{
				// We leave the default holdout composite priority at 0, since only be one actor per level is allowed.
				constexpr int32 DefaultPriority = 0;
				Subsystem->OverrideCompositeSettings(OverrideSettings, DefaultPriority);
			}
			else
			{
				Subsystem->ResetCompositeSettings();
			}
		}
	}
}

bool AHoldoutComposite::GetEnableOverrideSettings() const
{
	return bEnableOverrideSettings;
}

bool AHoldoutComposite::IsActive() const
{
	bool bIsActive = bIsEnabled;

#if WITH_EDITOR
	if (IsTemporarilyHiddenInEditor())
	{
		bIsActive = false;
	}
#endif

	return bIsActive;
}

void AHoldoutComposite::ApplyAllState()
{
	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());

	if (IsValid(Subsystem))
	{
		Subsystem->RegisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));

		if (!CompositePostProcessMaterials.IsEmpty())
		{
			Subsystem->SetCompositePostProcessMaterials(CompositePostProcessMaterials);
		}

		if (bEnableOverrideSettings)
		{
			// We leave the default holdout composite priority at 0, since only be one actor per level is allowed.
			constexpr int32 DefaultPriority = 0;
			Subsystem->OverrideCompositeSettings(OverrideSettings, DefaultPriority);
		}

		if (bCompositeTextureOverrideRender)
		{
			Subsystem->SetCompositeTextureOverride(CompositeTexture);
		}

		SetMaterialParameterOnCompositeMeshes(
			[this](UMaterialInstanceDynamic* MID)
			{
				MID->SetTextureParameterValue(TEXT("CompositeTexture"), CompositeTexture.Get());
			}
		);
	}
}

void AHoldoutComposite::RemoveAllState()
{
	UHoldoutCompositeSubsystem* Subsystem = UWorld::GetSubsystem<UHoldoutCompositeSubsystem>(GetWorld());
	
	if (IsValid(Subsystem))
	{
		// TODO: We probably want an unregister all method instead, since there can only be one actor anyway.
		Subsystem->UnregisterPrimitives(UE::HoldoutComposite::Private::GetPrimitives(CompositeMeshActors));
		Subsystem->ResetCompositePostProcessMaterials();
		Subsystem->ResetCompositeSettings();
		Subsystem->SetCompositeTextureOverride(nullptr);
	}
}

void AHoldoutComposite::SetMaterialParameterOnCompositeMeshes(TFunction<void(UMaterialInstanceDynamic* MID)> ApplyFn)
{
	using namespace UE::HoldoutComposite::Private;

	TArray<UPrimitiveComponent*> Primitives = GetPrimitives(CompositeMeshActors);
	
	for (UPrimitiveComponent* Primitive : Primitives)
	{
		if (!IsValid(Primitive))
		{
			continue;
		}

		for (int32 ElementIndex = 0; ElementIndex < Primitive->GetNumMaterials(); ElementIndex++)
		{
			UMaterialInterface* Material = Primitive->GetMaterial(ElementIndex);
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material);
			if (!MID)
			{
				MID = Primitive->CreateAndSetMaterialInstanceDynamicFromMaterial(ElementIndex, Material);
			}

			ApplyFn(MID);
		}
	}
}

