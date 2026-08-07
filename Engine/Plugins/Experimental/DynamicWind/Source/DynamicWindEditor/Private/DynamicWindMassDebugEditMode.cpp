// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindMassDebugEditMode.h"

#include "Animation/DebugSkelMeshComponent.h"
#include "AssetEditorModeManager.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "DynamicWindSkeletalData.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "IPersonaPreviewScene.h"
#include "PersonaSelectionProxies.h"
#include "PrimitiveDrawingUtils.h"
#include "ReferenceSkeleton.h"
#include "Types/SlateEnums.h"
#include "SceneManagement.h"
#include "SceneView.h"

#define LOCTEXT_NAMESPACE "DynamicWindMassDebugEditMode"

const FEditorModeID FDynamicWindMassDebugEditMode::ModeId(TEXT("EM_DynamicWindMassDebug"));

namespace DynamicWindMassViewer
{
	static const FLinearColor CenterOfMassColor(1.60f, 0.45f, 0.00f);     // amber
	static const FLinearColor CenterOfPressureColor(0.00f, 1.40f, 1.70f); // cyan
	static const FLinearColor InertiaColor(1.50f, 0.00f, 1.70f);          // violet
	static const FLinearColor DragAreaColor(0.10f, 1.70f, 0.45f);         // spring green
	static const FLinearColor SectionRingColor(1.80f, 1.60f, 0.10f);      // hot yellow

	static constexpr float UnselectedDim = 0.35f;
	static constexpr float MetersToCm = 100.0f;
	static constexpr float TrueScaleMinRadiusCm = 0.05f;
	static constexpr int32 RingSides = 24;

	static FLinearColor Scaled(const FLinearColor& Color, float Scale)
	{
		return FLinearColor(Color.R * Scale, Color.G * Scale, Color.B * Scale, Color.A);
	}

	static float MassRadius(float MassKg, float Scale)
	{
		return Scale * FMath::Pow(FMath::Max(MassKg, KINDA_SMALL_NUMBER), 1.0f / 3.0f);
	}

	static float AreaRadius(float AreaMetersSq, float Scale)
	{
		return Scale * FMath::Sqrt(FMath::Max(AreaMetersSq, KINDA_SMALL_NUMBER));
	}

	static void ResolveFields(const FDynamicWindMeshBoneData& BoneData, EDynamicWindMassViewerField Field,
		float& OutMass, float& OutDragArea, float& OutInertia,
		FVector& OutCenterOfMass, FVector& OutCenterOfPressure)
	{
		switch (Field)
		{
		case EDynamicWindMassViewerField::Subtree:
			OutMass = BoneData.SubtreeMass;
			OutDragArea = BoneData.SubtreeDragArea;
			OutInertia = BoneData.SubtreeInertiaAboutCOM;
			OutCenterOfMass = FVector(BoneData.SubtreeCenterOfMassOffset);
			OutCenterOfPressure = FVector(BoneData.SubtreeCenterOfPressureOffset);
			break;
		case EDynamicWindMassViewerField::Self:
		default:
			OutMass = BoneData.Mass;
			OutDragArea = BoneData.DragArea;
			OutInertia = BoneData.InertiaAboutCenterOfMass;
			OutCenterOfMass = FVector(BoneData.CenterOfMassOffset);
			OutCenterOfPressure = FVector(BoneData.CenterOfPressureOffset);
			break;
		}
	}

	static float GyrationRadiusCm(float InertiaKgM2, float MassKg)
	{
		if (InertiaKgM2 <= 0.0f || MassKg <= KINDA_SMALL_NUMBER)
		{
			return 0.0f;
		}
		return FMath::Sqrt(InertiaKgM2 / MassKg) * MetersToCm;
	}

	static float EquivalentAreaRadiusCm(float AreaMetersSq)
	{
		if (AreaMetersSq <= 0.0f)
		{
			return 0.0f;
		}
		return FMath::Sqrt(AreaMetersSq / UE_PI) * MetersToCm;
	}

	static FVector ResolveSectionAxis(const FTransform& LiveBoneWorld, const FVector& ParentWorldOrigin, bool bHasParent)
	{
		if (bHasParent)
		{
			const FVector Delta = LiveBoneWorld.GetLocation() - ParentWorldOrigin;
			if (!Delta.IsNearlyZero())
			{
				return Delta.GetSafeNormal();
			}
		}
		return LiveBoneWorld.GetUnitAxis(EAxis::X);
	}
}

IPersonaPreviewScene& FDynamicWindMassDebugEditMode::GetAnimPreviewScene() const
{
	// FEdMode::Owner is the mode manager; for a persona/skeletal-mesh editor it is an
	// FAssetEditorModeManager whose preview scene is the IPersonaPreviewScene.
	return *static_cast<IPersonaPreviewScene*>(static_cast<FAssetEditorModeManager*>(Owner)->GetPreviewScene());
}

const UDynamicWindSkeletalData* FDynamicWindMassDebugEditMode::ResolveSkeletalData(USkeletalMesh*& OutMesh) const
{
	OutMesh = nullptr;

	const UDebugSkelMeshComponent* PreviewComponent = GetAnimPreviewScene().GetPreviewMeshComponent();
	if (PreviewComponent == nullptr)
	{
		return nullptr;
	}

	USkeletalMesh* Mesh = PreviewComponent->GetSkeletalMeshAsset();
	if (Mesh == nullptr)
	{
		return nullptr;
	}

	OutMesh = Mesh;
	return Mesh->GetAssetUserData<UDynamicWindSkeletalData>();
}

void FDynamicWindMassDebugEditMode::EnsureRefPose(USkeletalMesh* Mesh) const
{
	if (Mesh == nullptr)
	{
		return;
	}

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const int32 NumBones = RefSkeleton.GetNum();

	const TArray<FTransform>& LocalPose = RefSkeleton.GetRefBonePose();

	// Rebuilt on every call. A bind-pose edit mutates this array in place, so neither its address nor
	// the bone count distinguishes a stale cache from a live one.
	CachedRefPoseComponentSpace.SetNum(NumBones);
	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		const int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
		if (ParentIndex == INDEX_NONE)
		{
			CachedRefPoseComponentSpace[BoneIndex] = LocalPose[BoneIndex];
		}
		else
		{
			CachedRefPoseComponentSpace[BoneIndex] = LocalPose[BoneIndex] * CachedRefPoseComponentSpace[ParentIndex];
		}
	}
}

FVector FDynamicWindMassDebugEditMode::ComputeGizmoWorldPosition(int32 BoneIndex, const FTransform& LiveBoneWorld, const FVector& BindPoseComponentSpaceOffset) const
{
	if (!CachedRefPoseComponentSpace.IsValidIndex(BoneIndex))
	{
		return LiveBoneWorld.GetLocation();
	}

	const FVector BoneLocalOffset = CachedRefPoseComponentSpace[BoneIndex].InverseTransformVector(BindPoseComponentSpaceOffset);
	return LiveBoneWorld.TransformPosition(BoneLocalOffset);
}

void FDynamicWindMassDebugEditMode::Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI)
{
	FAnimationEditMode::Render(View, Viewport, PDI);

	const TSharedPtr<FDynamicWindMassViewerState> State = ViewerState.Pin();
	if (!State.IsValid())
	{
		return;
	}

	USkeletalMesh* Mesh = nullptr;
	const UDynamicWindSkeletalData* SkeletalData = ResolveSkeletalData(Mesh);
	if (SkeletalData == nullptr || Mesh == nullptr)
	{
		return;
	}

	const UDebugSkelMeshComponent* PreviewComponent = GetAnimPreviewScene().GetPreviewMeshComponent();
	if (PreviewComponent == nullptr)
	{
		return;
	}

	EnsureRefPose(Mesh);

	const int32 SelectedBoneIndex = GetAnimPreviewScene().GetSelectedBoneIndex();
	const bool  bHasSelection     = SelectedBoneIndex >= 0;
	const int32 NumBones = FMath::Min(CachedRefPoseComponentSpace.Num(), SkeletalData->MeshBoneData.Num());

	for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
	{
		const bool bSelected = (BoneIndex == SelectedBoneIndex);
		if (!bSelected && !State->bShowAllBones)
		{
			continue;
		}

		const float Tint = (!bHasSelection || bSelected) ? 1.0f : DynamicWindMassViewer::UnselectedDim;

		float Mass = 0.0f;
		float DragArea = 0.0f;
		float Inertia = 0.0f;
		FVector CenterOfMassOffset = FVector::ZeroVector;
		FVector CenterOfPressureOffset = FVector::ZeroVector;
		const FDynamicWindMeshBoneData& BoneData = SkeletalData->MeshBoneData[BoneIndex];
		DynamicWindMassViewer::ResolveFields(BoneData, State->Field, Mass, DragArea, Inertia, CenterOfMassOffset, CenterOfPressureOffset);

		const FTransform LiveBoneWorld(PreviewComponent->GetBoneMatrix(BoneIndex));
		const FVector BoneWorldOrigin = LiveBoneWorld.GetLocation();

		if (PDI->IsHitTesting())
		{
			const FName BoneName = Mesh->GetRefSkeleton().GetBoneName(BoneIndex);
			PDI->SetHitProxy(new HPersonaBoneHitProxy(BoneIndex, BoneName));
		}

		if (State->bShowCenterOfMass)
		{
			const FVector CenterOfMassWorld = ComputeGizmoWorldPosition(BoneIndex, LiveBoneWorld, CenterOfMassOffset);
			const FLinearColor Color = DynamicWindMassViewer::Scaled(DynamicWindMassViewer::CenterOfMassColor, Tint);
			const float Radius = DynamicWindMassViewer::MassRadius(Mass, State->SphereScale);
			DrawWireSphere(PDI, CenterOfMassWorld, Color, Radius, 16, SDPG_Foreground);
			PDI->DrawLine(BoneWorldOrigin, CenterOfMassWorld, Color, SDPG_Foreground);
		}

		if (State->bShowCenterOfPressure)
		{
			const FVector CenterOfPressureWorld = ComputeGizmoWorldPosition(BoneIndex, LiveBoneWorld, CenterOfPressureOffset);
			const FLinearColor Color = DynamicWindMassViewer::Scaled(DynamicWindMassViewer::CenterOfPressureColor, Tint);
			const float Radius = DynamicWindMassViewer::AreaRadius(DragArea, State->SphereScale);
			DrawWireSphere(PDI, CenterOfPressureWorld, Color, Radius, 16, SDPG_Foreground);
		}

		if (State->bShowInertia)
		{
			const float RadiusCm = DynamicWindMassViewer::GyrationRadiusCm(Inertia, Mass);
			if (RadiusCm > 0.0f)
			{
				const FVector CenterOfMassWorld = ComputeGizmoWorldPosition(BoneIndex, LiveBoneWorld, CenterOfMassOffset);
				const FLinearColor Color = DynamicWindMassViewer::Scaled(DynamicWindMassViewer::InertiaColor, Tint);
				DrawWireSphere(PDI, CenterOfMassWorld, Color, RadiusCm, DynamicWindMassViewer::RingSides, SDPG_Foreground);
			}
		}

		const int32 ParentBoneIndex = Mesh->GetRefSkeleton().GetParentIndex(BoneIndex);
		const bool  bHasParent      = ParentBoneIndex != INDEX_NONE;
		const FVector ParentWorldOrigin = bHasParent
			? FTransform(PreviewComponent->GetBoneMatrix(ParentBoneIndex)).GetLocation()
			: BoneWorldOrigin;
		const FVector SectionAxis = DynamicWindMassViewer::ResolveSectionAxis(LiveBoneWorld, ParentWorldOrigin, bHasParent);
		FVector SectionX, SectionY;
		SectionAxis.FindBestAxisVectors(SectionX, SectionY);

		if (State->bShowDragAreaDisc)
		{
			const float RadiusCm = DynamicWindMassViewer::EquivalentAreaRadiusCm(DragArea);
			if (RadiusCm > 0.0f)
			{
				const FVector CenterOfPressureWorld = ComputeGizmoWorldPosition(BoneIndex, LiveBoneWorld, CenterOfPressureOffset);
				const FLinearColor Color = DynamicWindMassViewer::Scaled(DynamicWindMassViewer::DragAreaColor, Tint);
				DrawCircle(PDI, CenterOfPressureWorld, SectionX, SectionY, Color, RadiusCm,
					DynamicWindMassViewer::RingSides, SDPG_Foreground);
			}
		}

		if (State->bShowSectionRing)
		{
			const float SourceRadiusM = BoneData.CrossSectionRadius;
			if (SourceRadiusM > 0.0f)
			{
				const float RadiusCm = FMath::Max(SourceRadiusM * DynamicWindMassViewer::MetersToCm,
					DynamicWindMassViewer::TrueScaleMinRadiusCm);
				const FLinearColor Color = DynamicWindMassViewer::Scaled(DynamicWindMassViewer::SectionRingColor, Tint);
				DrawCircle(PDI, BoneWorldOrigin, SectionX, SectionY, Color, RadiusCm,
					DynamicWindMassViewer::RingSides, SDPG_Foreground);
			}
		}

		PDI->SetHitProxy(nullptr);
	}
}

bool FDynamicWindMassDebugEditMode::HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click)
{
	if (HitProxy != nullptr && HitProxy->IsA(HPersonaBoneHitProxy::StaticGetType()))
	{
		const HPersonaBoneHitProxy* BoneProxy = static_cast<HPersonaBoneHitProxy*>(HitProxy);
		GetAnimPreviewScene().SetSelectedBone(BoneProxy->BoneName, ESelectInfo::OnMouseClick);
		return true;
	}

	return FAnimationEditMode::HandleClick(InViewportClient, HitProxy, Click);
}

void FDynamicWindMassDebugEditMode::DrawHUD(FEditorViewportClient* ViewportClient, FViewport* Viewport, const FSceneView* View, FCanvas* Canvas)
{
	FAnimationEditMode::DrawHUD(ViewportClient, Viewport, View, Canvas);

	const TSharedPtr<FDynamicWindMassViewerState> State = ViewerState.Pin();
	if (!State.IsValid() || View == nullptr || Canvas == nullptr)
	{
		return;
	}

	USkeletalMesh* Mesh = nullptr;
	const UDynamicWindSkeletalData* SkeletalData = ResolveSkeletalData(Mesh);
	if (SkeletalData == nullptr || Mesh == nullptr)
	{
		return;
	}

	const UDebugSkelMeshComponent* PreviewComponent = GetAnimPreviewScene().GetPreviewMeshComponent();
	const int32 SelectedBoneIndex = GetAnimPreviewScene().GetSelectedBoneIndex();
	if (PreviewComponent == nullptr || !SkeletalData->MeshBoneData.IsValidIndex(SelectedBoneIndex))
	{
		return;
	}

	EnsureRefPose(Mesh);
	if (!CachedRefPoseComponentSpace.IsValidIndex(SelectedBoneIndex))
	{
		return;
	}

	float Mass = 0.0f;
	float DragArea = 0.0f;
	float Inertia = 0.0f;
	FVector CenterOfMassOffset = FVector::ZeroVector;
	FVector CenterOfPressureOffset = FVector::ZeroVector;
	const FDynamicWindMeshBoneData& BoneData = SkeletalData->MeshBoneData[SelectedBoneIndex];
	DynamicWindMassViewer::ResolveFields(BoneData, State->Field, Mass, DragArea, Inertia, CenterOfMassOffset, CenterOfPressureOffset);

	const FTransform LiveBoneWorld(PreviewComponent->GetBoneMatrix(SelectedBoneIndex));
	const FVector AnchorOffset = State->bShowCenterOfMass
		? CenterOfMassOffset
		: (State->bShowCenterOfPressure ? CenterOfPressureOffset : FVector::ZeroVector);
	const FVector AnchorWorld = ComputeGizmoWorldPosition(SelectedBoneIndex, LiveBoneWorld, AnchorOffset);

	FVector2D PixelLocation;
	if (!View->WorldToPixel(AnchorWorld, PixelLocation))
	{
		return;
	}

	const float DPIScale = Canvas->GetDPIScale();
	const FVector2D LabelPosition((PixelLocation.X + 8.0f) / DPIScale, (PixelLocation.Y - 8.0f) / DPIScale);

	const float SectionRadiusM = BoneData.CrossSectionRadius;
	const FText Label = FText::FromString(FString::Printf(
		TEXT("Mass %.2f kg  |  Area %.3f m2  |  I %.4f kg*m2  |  Gyr %.1f cm  |  r %.2f mm"),
		Mass, DragArea, Inertia,
		DynamicWindMassViewer::GyrationRadiusCm(Inertia, Mass),
		SectionRadiusM * 1000.0f));
	FCanvasTextItem TextItem(LabelPosition, Label, GEngine->GetSmallFont(), FLinearColor::White);
	TextItem.EnableShadow(FLinearColor::Black);
	Canvas->DrawItem(TextItem);
}

bool FDynamicWindMassDebugEditMode::GetCameraTarget(FSphere& OutTarget) const
{
	USkeletalMesh* Mesh = nullptr;
	const UDynamicWindSkeletalData* SkeletalData = ResolveSkeletalData(Mesh);
	if (SkeletalData == nullptr || Mesh == nullptr)
	{
		return false;
	}

	const UDebugSkelMeshComponent* PreviewComponent = GetAnimPreviewScene().GetPreviewMeshComponent();
	const int32 SelectedBoneIndex = GetAnimPreviewScene().GetSelectedBoneIndex();
	if (PreviewComponent == nullptr || !SkeletalData->MeshBoneData.IsValidIndex(SelectedBoneIndex))
	{
		return false;
	}

	EnsureRefPose(Mesh);
	if (!CachedRefPoseComponentSpace.IsValidIndex(SelectedBoneIndex))
	{
		return false;
	}

	const FDynamicWindMeshBoneData& BoneData = SkeletalData->MeshBoneData[SelectedBoneIndex];
	const FTransform LiveBoneWorld(PreviewComponent->GetBoneMatrix(SelectedBoneIndex));
	const FVector CenterOfMassWorld = ComputeGizmoWorldPosition(SelectedBoneIndex, LiveBoneWorld, FVector(BoneData.CenterOfMassOffset));

	OutTarget.Center = CenterOfMassWorld;
	OutTarget.W = FMath::Max3(BoneData.LengthInMeters * 100.0f, DynamicWindMassViewer::MassRadius(BoneData.Mass, 5.0f), 25.0f);
	return true;
}

#undef LOCTEXT_NAMESPACE
