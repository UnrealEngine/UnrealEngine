// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterThumbnailRenderer.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterEditorActorInterface.h"

#include "SceneView.h"
#include "Components/SkeletalMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanCharacterThumbnailRenderer)

/////////////////////////////////////////////////////
// FMetaHumanCharacterThumbnailScene

FMetaHumanCharacterThumbnailScene::FMetaHumanCharacterThumbnailScene()
	: FThumbnailPreviewScene{}
{
	bForceAllUsedMipsResident = false;
}

void FMetaHumanCharacterThumbnailScene::CreatePreview(UMetaHumanCharacter* InCharacter)
{
	Character = InCharacter;
	PreviewActor = UMetaHumanCharacterEditorSubsystem::Get()->CreateMetaHumanCharacterEditorActor(Character.Get(), GetWorld());

	// Force LOD0 for the thumbnail
	PreviewActor->SetForcedLOD(0);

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

	UMetaHumanCharacterThumbnailInfo* ThumbnailInfo = Cast<UMetaHumanCharacterThumbnailInfo>(Character->ThumbnailInfo);

	if (ThumbnailInfo == nullptr)
	{
		ThumbnailInfo = UMetaHumanCharacterThumbnailInfo::StaticClass()->GetDefaultObject<UMetaHumanCharacterThumbnailInfo>();
	}

	FBoxSphereBounds Bounds{};

	switch (ThumbnailInfo->CameraPosition)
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

void UMetaHumanCharacterThumbnailRenderer::Draw(UObject* InObject, int32 InX, int32 InY, uint32 InWidth, uint32 InHeight, FRenderTarget* InRenderTarget, class FCanvas* InCanvas, bool bInAdditionalViewFamily)
{
	if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(InObject))
	{
		if (!ThumbnailScene.IsValid())
		{
			ThumbnailScene = MakeUnique<FMetaHumanCharacterThumbnailScene>();
		}

		ThumbnailScene->CreatePreview(Character);

		FSceneViewFamilyContext ViewFamily(
			FSceneViewFamily::ConstructionValues(InRenderTarget, ThumbnailScene->GetScene(), FEngineShowFlags(ESFIM_Game))
			.SetTime(UThumbnailRenderer::GetTime())
			.SetAdditionalViewFamily(bInAdditionalViewFamily));

		ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
		ViewFamily.EngineShowFlags.MotionBlur = 0;
		ViewFamily.EngineShowFlags.LOD = 0;

		RenderViewFamily(InCanvas, &ViewFamily, ThumbnailScene->CreateView(&ViewFamily, InX, InY, InWidth, InHeight));
		
		ThumbnailScene->DestroyPreview();
	}
}

void UMetaHumanCharacterThumbnailRenderer::BeginDestroy()
{
	ThumbnailScene.Reset();

	Super::BeginDestroy();
}
