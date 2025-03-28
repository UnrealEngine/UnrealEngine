// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterThumbnailRenderer.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorActorInterface.h"

#include "SceneView.h"
#include "Components/SkeletalMeshComponent.h"
#include "ObjectTools.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCharacterThumbnailRenderer)

/////////////////////////////////////////////////////
// FMetaHumanCharacterThumbnailScene

FMetaHumanCharacterThumbnailScene::FMetaHumanCharacterThumbnailScene()
	: FThumbnailPreviewScene{}
{
	bForceAllUsedMipsResident = false;
}

void FMetaHumanCharacterThumbnailScene::CreatePreview(UMetaHumanCharacter* InCharacter, EMetaHumanCharacterThumbnailCameraPosition InCameraPosition)
{
	Character = InCharacter;
	CameraPosition = InCameraPosition;
	PreviewActor = UMetaHumanCharacterEditorSubsystem::Get()->CreateMetaHumanCharacterEditorActor(Character.Get(), GetWorld());

	// Force LOD0 for the thumbnail
	PreviewActor->SetForcedLOD(0);

	// Nothing special to setup for the character camera view, use the character actor as-is.
	if (InCameraPosition == EMetaHumanCharacterThumbnailCameraPosition::Character)
	{
		return;
	}

	AActor* Actor = Cast<AActor>(PreviewActor.GetObject());
	check(Actor);

	TSet<UActorComponent*> ActorComponents = Actor->GetComponents();

	// Hide all scene components except for the body and face
	for (UActorComponent* Component : ActorComponents)
	{
		if (USceneComponent* SceneComponent = Cast<USceneComponent>(Component))
		{
			if (SceneComponent != PreviewActor->GetFaceComponent() &&
				SceneComponent != PreviewActor->GetBodyComponent())
			{
				SceneComponent->SetVisibility(false);
			}
		}
	}

	// TODO: Apply materials to this actor. Try to assign preview materials, if available.
}

void FMetaHumanCharacterThumbnailScene::DestroyPreview()
{
	if (AActor* PrevActor = Cast<AActor>(PreviewActor.GetObject()))
	{
		PrevActor->Destroy();
	}
	PreviewActor = nullptr;
}

void FMetaHumanCharacterThumbnailScene::GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const
{
	if (PreviewActor == nullptr || !Character.IsValid())
	{
		return;
	}

	FBoxSphereBounds Bounds{};

	switch (CameraPosition)
	{
		case EMetaHumanCharacterThumbnailCameraPosition::Face:
			Bounds = PreviewActor->GetFaceComponent()->Bounds;
			break;
		case EMetaHumanCharacterThumbnailCameraPosition::Body:
			Bounds = PreviewActor->GetBodyComponent()->Bounds;
			break;
		case EMetaHumanCharacterThumbnailCameraPosition::Character:
			Bounds = PreviewActor->GetFaceComponent()->Bounds + PreviewActor->GetBodyComponent()->Bounds;
			break;
		default:
			checkNoEntry()
	}

	const float HalfFOVRadians = FMath::DegreesToRadians<float>(InFOVDegrees) * 0.5f;
	const float HalfMeshSize = Bounds.SphereRadius;
	const float TargetDistance = HalfMeshSize / FMath::Tan(HalfFOVRadians);

	OutOrigin = FVector(0, 0, -Bounds.Origin.Z);
	OutOrbitPitch = 0.0f;
	OutOrbitYaw = 180.0f;
	OutOrbitZoom = TargetDistance;
}

/////////////////////////////////////////////////////
// UMetaHumanCharacterThumbnailRenderer

bool UMetaHumanCharacterThumbnailRenderer::CanVisualizeAsset(UObject* InObject)
{
	if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(InObject))
	{
		return Character->IsCharacterValid()
			&& UMetaHumanCharacterEditorSubsystem::Get()->IsObjectAddedForEditing(Character);
	}

	return false;
}

void UMetaHumanCharacterThumbnailRenderer::Draw(UObject* InObject, int32 InX, int32 InY, uint32 InWidth, uint32 InHeight, FRenderTarget* InRenderTarget, FCanvas* InCanvas, bool bInAdditionalViewFamily)
{
	if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(InObject))
	{
		if (!ThumbnailScene.IsValid())
		{
			ThumbnailScene = MakeUnique<FMetaHumanCharacterThumbnailScene>();
		}

		ThumbnailScene->CreatePreview(Character, CameraPosition);

		FSceneViewFamilyContext ViewFamily(
			FSceneViewFamily::ConstructionValues(InRenderTarget, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game))
			.SetTime(UThumbnailRenderer::GetTime())
			.SetAdditionalViewFamily(bInAdditionalViewFamily));

		ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
		ViewFamily.EngineShowFlags.MotionBlur = 0;
		ViewFamily.EngineShowFlags.LOD = 0;

		RenderViewFamily(InCanvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, InX, InY, InWidth, InHeight));
		
		ThumbnailScene->DestroyPreview();

		// Revert back to using character camera just so we don't accidentally render face or body for the asset thumbnail
		CameraPosition = EMetaHumanCharacterThumbnailCameraPosition::Character;
	}
}

EThumbnailRenderFrequency UMetaHumanCharacterThumbnailRenderer::GetThumbnailRenderFrequency(UObject* Object) const
{
	return EThumbnailRenderFrequency::OnAssetSave;
}

void UMetaHumanCharacterThumbnailRenderer::BeginDestroy()
{
	ThumbnailScene.Reset();

	Super::BeginDestroy();
}
