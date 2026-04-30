// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSkeletonVisualizerComponent.h"

#include "PrimitiveDrawInterface.h"
#include "ProceduralVegetationEditorModule.h"
#include "PVEditorSettings.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Engine/StaticMesh.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVTreeFacade.h"

#include "Helpers/PVUtilities.h"

#include "UObject/ConstructorHelpers.h"

UPVSkeletonVisualizerComponent::UPVSkeletonVisualizerComponent()
	: SkeletonCollection(nullptr)
{
	bAutoActivate = true;
	bTickInEditor = true;
	PrimaryComponentTick.bCanEverTick = true;
	bUseEditorCompositing = true;
	SetGenerateOverlapEvents(false);
	SetIgnoreStreamingManagerUpdate(true);
	
	bUseMeshPreview = GetDefault<UPVEditorSettings>()->bUseMeshSkeletonPreview;

	BBox = FBox(ForceInit);
	Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector::OneVector, 1);

	PointSphereISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("PointSpheresISM"));
	PointSphereISM->SetupAttachment(this);
	PointSphereISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// Sphere asset mesh-space radius = 50; instances are scaled by pscale/50 so world-space radius == pscale
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMeshFinder(TEXT("/Engine/BasicShapes/Sphere"));
	if (SphereMeshFinder.Succeeded())
	{
		PointSphereISM->SetStaticMesh(SphereMeshFinder.Object);
	}
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> SphereMat(TEXT("/ProceduralVegetationEditor/Materials/FoliageAttachmentPointMaterial.FoliageAttachmentPointMaterial"));
	if (SphereMat.Succeeded())
	{
		PointSphereISM->SetMaterial(0, SphereMat.Object);
	}

	EdgeCylinderMeshComp = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("EdgeCylinders"));
	EdgeCylinderMeshComp->SetupAttachment(this);
	EdgeCylinderMeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> CylMat(TEXT("/ProceduralVegetationEditor/Materials/PreviewTrunkMaterial.PreviewTrunkMaterial"));
	if (CylMat.Succeeded())
	{
		EdgeCylinderMeshComp->SetOverrideRenderMaterial(CylMat.Object);
	}
}

const FManagedArrayCollection* UPVSkeletonVisualizerComponent::GetCollection() const
{
	return SkeletonCollection;
}

static void AppendTaperedCylinder(
	UE::Geometry::FDynamicMesh3& Mesh,
	const FVector& PosA, const FVector& PosB,
	float RadiusA, float RadiusB,
	const FVector3f& ColorA, const FVector3f& ColorB,
	int32 NumSides = 6)
{
	const FVector Dir = PosB - PosA;
	if (Dir.IsNearlyZero())
	{
		return;
	}

	FVector AxisX, AxisY;
	Dir.GetSafeNormal().FindBestAxisVectors(AxisX, AxisY);

	UE::Geometry::FDynamicMeshColorOverlay* ColorOverlay = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryColors() : nullptr;

	TArray<int32> BotVerts, TopVerts;
	TArray<int32> BotColorEls, TopColorEls;
	BotVerts.Reserve(NumSides);
	TopVerts.Reserve(NumSides);
	BotColorEls.Reserve(NumSides);
	TopColorEls.Reserve(NumSides);

	for (int32 i = 0; i < NumSides; ++i)
	{
		const float Angle = 2.0f * UE_PI * float(i) / float(NumSides);
		const FVector Radial = FMath::Cos(Angle) * AxisX + FMath::Sin(Angle) * AxisY;

		BotVerts.Add(Mesh.AppendVertex(FVector3d(PosA + RadiusA * Radial)));
		TopVerts.Add(Mesh.AppendVertex(FVector3d(PosB + RadiusB * Radial)));

		if (ColorOverlay)
		{
			BotColorEls.Add(ColorOverlay->AppendElement(FVector4f(ColorA.X, ColorA.Y, ColorA.Z, 1.0f)));
			TopColorEls.Add(ColorOverlay->AppendElement(FVector4f(ColorB.X, ColorB.Y, ColorB.Z, 1.0f)));
		}
	}

	for (int32 i = 0; i < NumSides; ++i)
	{
		const int32 Next = (i + 1) % NumSides;

		// Outward-facing winding: CCW when viewed from outside the cylinder
		const int32 Tri1 = Mesh.AppendTriangle(BotVerts[i], BotVerts[Next], TopVerts[i]);
		const int32 Tri2 = Mesh.AppendTriangle(BotVerts[Next], TopVerts[Next], TopVerts[i]);

		if (ColorOverlay && Tri1 >= 0 && Tri2 >= 0)
		{
			ColorOverlay->SetTriangle(Tri1, UE::Geometry::FIndex3i(BotColorEls[i], BotColorEls[Next], TopColorEls[i]));
			ColorOverlay->SetTriangle(Tri2, UE::Geometry::FIndex3i(BotColorEls[Next], TopColorEls[Next], TopColorEls[i]));
		}
	}
}

void UPVSkeletonVisualizerComponent::SetCollection(const FManagedArrayCollection* const InSkeletonCollection)
{
	if (InSkeletonCollection == nullptr)
	{
		return;
	}

	const PV::Facades::FBranchFacade BranchFacade(*InSkeletonCollection);
	const PV::Facades::FPointFacade PointFacade(*InSkeletonCollection);
	if (!BranchFacade.IsValid() || !PointFacade.IsValid())
	{
		UE_LOGF(LogProceduralVegetationEditor, Error, "Failed to setup data viewport, Collection data is not valid for Procedural Vegetation.");
		return;
	}

	SkeletonCollection = InSkeletonCollection;

	TArray<FLinearColor> PointColors = GetVisualizationColors();

	const TManagedArray<FVector3f>& PointsPositions = PointFacade.GetPositions();

	Flush();
	InitBounds();

	if (bUseMeshPreview)
	{
		const TManagedArray<float>& PointScales = PointFacade.GetPointScales();

		PointSphereISM->SetVisibility(true);
		EdgeCylinderMeshComp->SetVisibility(true);
		PointSphereISM->ClearInstances();

		// Points as instanced spheres — sphere mesh has mesh-space radius 50, so scale by pscale/50
		PointSphereISM->SetNumCustomDataFloats(3);
		for (int32 PointIndex = 0; PointIndex < PointFacade.GetElementCount(); ++PointIndex)
		{
			const FVector Pos(PointsPositions[PointIndex]);
			BBox += Pos;
			const float Scale = (PointScales[PointIndex] / 50.0f) * 1.1f;
			const int32 InstanceId = PointSphereISM->AddInstance(FTransform(FRotator::ZeroRotator, Pos, FVector(Scale)), /*bWorldSpace=*/false);

			PointSphereISM->SetCustomDataValue(InstanceId, 0, PointColors[PointIndex].R, false);
			PointSphereISM->SetCustomDataValue(InstanceId, 1, PointColors[PointIndex].G, false);
			PointSphereISM->SetCustomDataValue(InstanceId, 2, PointColors[PointIndex].B, false);
		}
		PointSphereISM->MarkRenderStateDirty();

		// Edges as tapered cylinders with vertex colors via primary color overlay
		UE::Geometry::FDynamicMesh3 EdgeMesh;
		EdgeMesh.EnableAttributes();
		EdgeMesh.Attributes()->EnablePrimaryColors();

		for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
		{
			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
			for (int32 BranchPointIndex = 1; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
			{
				const int32 IndexA = BranchPoints[BranchPointIndex - 1];
				const int32 IndexB = BranchPoints[BranchPointIndex];

				AppendTaperedCylinder(
					EdgeMesh,
					FVector(PointsPositions[IndexA]), FVector(PointsPositions[IndexB]),
					PointScales[IndexA], PointScales[IndexB],
					FVector3f(PointColors[IndexA]), FVector3f(PointColors[IndexB])
				);
			}
		}

		EdgeCylinderMeshComp->SetMesh(MoveTemp(EdgeMesh));
	}
	else
	{
		PointSphereISM->SetVisibility(false);
		EdgeCylinderMeshComp->SetVisibility(false);

		// Draw lines via UPVLineBatchComponent
		for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
		{
			const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
			FVector PreviousPosition = FVector(PointsPositions[BranchPoints[0]]);
			BBox += PreviousPosition;
			for (int32 BranchPointIndex = 1; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
			{
				const int32 PointIndex = BranchPoints[BranchPointIndex];
				const FVector CurrentPosition = FVector(PointsPositions[PointIndex]);
				AddLine(PreviousPosition, CurrentPosition, PointColors[PointIndex], ESceneDepthPriorityGroup::SDPG_World, EPointDrawSettings::End);
				PreviousPosition = CurrentPosition;
				BBox += CurrentPosition;
			}
		}
	}
}

ESkeletonVisualizationModes UPVSkeletonVisualizerComponent::GetVisualizationMode() const
{
	return CurrentVisualizationMode;
}

void UPVSkeletonVisualizerComponent::SetVisualizationMode(ESkeletonVisualizationModes InMode)
{
	CurrentVisualizationMode = InMode;
	SetCollection(GetCollection());
}

void UPVSkeletonVisualizerComponent::SetUseMeshPreview(bool bInUseMeshPreview)
{
	bUseMeshPreview = bInUseMeshPreview;
	SetCollection(GetCollection());
}

bool UPVSkeletonVisualizerComponent::IsUsingMeshPreview() const
{
	return bUseMeshPreview;
}

TArray<FLinearColor> UPVSkeletonVisualizerComponent::GetVisualizationColors() const
{
	const int32 NumPoints = SkeletonCollection->NumElements(PV::GroupNames::PointGroup);

	TArray<FLinearColor> PointColors;
	PointColors.Init(FLinearColor::White, NumPoints);

	TArray<float> VisualizationValues = PV::Facades::FTreeFacade::GetVisualizationValues(*SkeletonCollection, CurrentVisualizationMode);

	if (VisualizationValues.IsEmpty())
	{
		return PointColors;
	}

	const float MaxValue = *Algo::MaxElement(VisualizationValues);
	const float MinValue = *Algo::MinElement(VisualizationValues);
	const float Range = MaxValue - MinValue;

	if (Range < UE_SMALL_NUMBER)
	{
		PointColors.Init(FLinearColor::Black, NumPoints);
	}
	else
	{
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			PointColors[Index] = PV::Utilities::GetRandomHueColor(1 - (VisualizationValues[Index] - MinValue) / Range);
		}
	}

	return PointColors;
}
