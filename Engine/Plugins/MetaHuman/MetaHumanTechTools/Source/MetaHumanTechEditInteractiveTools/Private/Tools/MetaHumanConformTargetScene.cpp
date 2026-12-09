// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanConformTargetScene.h"
#include "Tools/MetaHumanTargetPreviewBuilder.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "InteractiveToolObjects.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanConformTargetScene)

void UMetaHumanConformTargetScene::Initialize(UWorld* InWorld)
{
	if (!IsValid(InWorld) || IsValid(PreviewActor))
	{
		return;
	}

	PreviewActor = InWorld->SpawnActor<AInternalToolFrameworkActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (!IsValid(PreviewActor))
	{
		return;
	}

	USceneComponent* RootComponent = NewObject<USceneComponent>(PreviewActor);
	PreviewActor->SetRootComponent(RootComponent);
	RootComponent->RegisterComponent();
}

void UMetaHumanConformTargetScene::Shutdown()
{
	ClearTargetMeshes();
	if (IsValid(PreviewActor))
	{
		PreviewActor->Destroy();
	}
	PreviewActor = nullptr;
}

void UMetaHumanConformTargetScene::ClearTargetMeshes()
{
	MeshTrees.Reset();
	PreparedMeshes.Reset();
	SlotKeys.Reset();
	for (UDynamicMeshComponent* Component : MeshComponents)
	{
		if (IsValid(Component))
		{
			Component->DestroyComponent();
		}
	}
	MeshComponents.Reset();
	SourceAssets.Reset();
	TargetPreviewMaterials.Reset();
	PreviewMaterialInstances.Reset();
	OverridePreviewMaterial = nullptr;
}

void UMetaHumanConformTargetScene::RemoveSlot(FName Slot)
{
	for (int32 Index = SlotKeys.Num() - 1; Index >= 0; --Index)
	{
		if (SlotKeys[Index] != Slot) { continue; }
		MeshTrees.RemoveAt(Index);
		PreparedMeshes.RemoveAt(Index);
		if (IsValid(MeshComponents[Index]))
		{
			MeshComponents[Index]->DestroyComponent();
		}
		MeshComponents.RemoveAt(Index);
		SourceAssets.RemoveAt(Index);
		TargetPreviewMaterials.RemoveAt(Index);
		PreviewMaterialInstances.RemoveAt(Index);
		SlotKeys.RemoveAt(Index);
	}
}

void UMetaHumanConformTargetScene::ReplaceSlot(FName Slot, UObject* Asset, UMaterialInterface* Material,
	const UE::MetaHuman::TargetPreview::FBuildResult& Result)
{
	RemoveSlot(Slot);
	for (const auto& Prepared : Result.Meshes)
	{
		UE::Geometry::FDynamicMesh3 Mesh(Prepared->Mesh);
		AddTargetMesh(MoveTemp(Mesh), Asset, Material, Slot, Prepared);
	}
}

bool UMetaHumanConformTargetScene::AddTargetMesh(UE::Geometry::FDynamicMesh3&& InMesh, UObject* InSourceAsset,
	UMaterialInterface* InPreviewMaterial, FName InSlot,
	TSharedPtr<const UE::MetaHuman::TargetPreview::FPreparedMesh, ESPMode::ThreadSafe> InPrepared)
{
	if (!IsValid(PreviewActor) || InMesh.TriangleCount() == 0)
	{
		return false;
	}

	if (!InPrepared)
	{
		auto Prepared = MakeShared<UE::MetaHuman::TargetPreview::FPreparedMesh, ESPMode::ThreadSafe>();
		Prepared->Mesh = InMesh;
		Prepared->Spatial = MakeUnique<UE::Geometry::FDynamicMeshAABBTree3>(&Prepared->Mesh);
		InPrepared = MoveTemp(Prepared);
	}

	UDynamicMeshComponent* Component = NewObject<UDynamicMeshComponent>(PreviewActor);
	// Use copied asset tangents when available; generated geometry needs them calculated.
	Component->SetTangentsType(InMesh.HasAttributes() && InMesh.Attributes()->HasTangentSpace()
		? EDynamicMeshComponentTangentsMode::ExternallyProvided
		: EDynamicMeshComponentTangentsMode::AutoCalculated);
	Component->SetMesh(MoveTemp(InMesh));
	Component->SetupAttachment(PreviewActor->GetRootComponent());
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetShadowsEnabled(false);
	Component->RegisterComponent();
	Component->SetWorldTransform(MeshTransform);

	const int32 ComponentIndex = MeshComponents.Add(Component);
	SourceAssets.Add(InSourceAsset);
	TargetPreviewMaterials.Add(InPreviewMaterial);
	PreviewMaterialInstances.Add(nullptr);
	SlotKeys.Add(InSlot);
	PreparedMeshes.Add(InPrepared);
	MeshTrees.Add(InPrepared ? InPrepared->Spatial.Get() : nullptr);
	ApplyMaterialToComponent(ComponentIndex);
	return true;
}

void UMetaHumanConformTargetScene::ApplyMaterialToComponent(int32 InComponentIndex)
{
	UDynamicMeshComponent* Component = MeshComponents[InComponentIndex];
	if (!IsValid(Component))
	{
		PreviewMaterialInstances[InComponentIndex] = nullptr;
		return;
	}
	Component->EmptyOverrideMaterials();
	PreviewMaterialInstances[InComponentIndex] = nullptr;

	UObject* SourceAsset = SourceAssets[InComponentIndex];
	int32 SlotCount = 1;
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(SourceAsset))
	{
		SlotCount = FMath::Max(1, StaticMesh->GetStaticMaterials().Num());
	}
	else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(SourceAsset))
	{
		SlotCount = FMath::Max(1, SkeletalMesh->GetMaterials().Num());
	}

	UMaterialInterface* PreviewMaterial = IsValid(OverridePreviewMaterial)
		? OverridePreviewMaterial.Get() : TargetPreviewMaterials[InComponentIndex].Get();
	if (bUsePreviewMaterial && IsValid(PreviewMaterial))
	{
		UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(PreviewMaterial, Component);
		PreviewMaterialInstances[InComponentIndex] = MID;
		MID->SetScalarParameterValue(TEXT("Opacity"), MaterialOpacity);
		MID->SetVectorParameterValue(TEXT("BaseColor"), MaterialColor);
		MID->SetScalarParameterValue(TEXT("DepthOffset"), MeshDepthOffset);
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			Component->SetMaterial(Slot, MID);
		}
		return;
	}

	for (int32 Slot = 0; Slot < SlotCount; ++Slot)
	{
		UMaterialInterface* Material = nullptr;
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(SourceAsset))
		{
			if (StaticMesh->GetStaticMaterials().IsValidIndex(Slot))
			{
				Material = StaticMesh->GetStaticMaterials()[Slot].MaterialInterface;
			}
		}
		else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(SourceAsset))
		{
			if (SkeletalMesh->GetMaterials().IsValidIndex(Slot))
			{
				Material = SkeletalMesh->GetMaterials()[Slot].MaterialInterface;
			}
		}
		Component->SetMaterial(Slot, Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface));
	}
}

void UMetaHumanConformTargetScene::SetTargetMaterialsFromMeshes()
{
	if (!bUsePreviewMaterial)
	{
		return;
	}
	bUsePreviewMaterial = false;
	for (int32 Index = 0; Index < MeshComponents.Num(); ++Index)
	{
		ApplyMaterialToComponent(Index);
	}
}

bool UMetaHumanConformTargetScene::SetTargetTranslucentMaterial(UMaterialInterface* InOverrideMaterial)
{
	if (InOverrideMaterial && !IsValid(InOverrideMaterial))
	{
		return false;
	}
	if (!bUsePreviewMaterial || OverridePreviewMaterial != InOverrideMaterial)
	{
		OverridePreviewMaterial = InOverrideMaterial;
		bUsePreviewMaterial = true;
		for (int32 Index = 0; Index < MeshComponents.Num(); ++Index)
		{
			ApplyMaterialToComponent(Index);
		}
	}
	// Source materials are the supported fallback when a slot has no preview material.
	return true;
}

void UMetaHumanConformTargetScene::SetMaterialOpacity(float InOpacity)
{
	MaterialOpacity = FMath::Clamp(InOpacity, 0.0f, 1.0f);
	for (UMaterialInstanceDynamic* MID : PreviewMaterialInstances)
	{
		if (IsValid(MID))
		{
			MID->SetScalarParameterValue(TEXT("Opacity"), MaterialOpacity);
		}
	}
}

void UMetaHumanConformTargetScene::SetMaterialColor(const FLinearColor& InColor)
{
	MaterialColor = InColor;
	for (UMaterialInstanceDynamic* MID : PreviewMaterialInstances)
	{
		if (IsValid(MID))
		{
			MID->SetVectorParameterValue(TEXT("BaseColor"), MaterialColor);
		}
	}
}

void UMetaHumanConformTargetScene::SetMeshDepthOffset(float InDepthOffset)
{
	MeshDepthOffset = InDepthOffset;
	for (UMaterialInstanceDynamic* MID : PreviewMaterialInstances)
	{
		if (IsValid(MID))
		{
			MID->SetScalarParameterValue(TEXT("DepthOffset"), MeshDepthOffset);
		}
	}
}

void UMetaHumanConformTargetScene::SetMeshLocation(const FVector& InLocation)
{
	MeshTransform.SetLocation(InLocation);
	for (UDynamicMeshComponent* Component : MeshComponents)
	{
		if (IsValid(Component))
		{
			Component->SetWorldLocation(InLocation);
		}
	}
}

void UMetaHumanConformTargetScene::SetMeshTransform(const FTransform& InTransform)
{
	MeshTransform = InTransform;
	for (UDynamicMeshComponent* Component : MeshComponents)
	{
		if (IsValid(Component))
		{
			Component->SetWorldTransform(InTransform);
		}
	}
}

FBox UMetaHumanConformTargetScene::GetTargetMeshBounds() const
{
	FBox Bounds(ForceInit);
	for (const UDynamicMeshComponent* Component : MeshComponents)
	{
		if (IsValid(Component))
		{
			Bounds += Component->Bounds.GetBox();
		}
	}
	return Bounds;
}

bool UMetaHumanConformTargetScene::HitTestMesh(
	const FRay& InRay, bool bSelectClosestVertex, FMetaHumanConformTargetHitResult& OutHitResult) const
{
	OutHitResult = FMetaHumanConformTargetHitResult();
	double NearestDistance = TNumericLimits<double>::Max();

	for (int32 Index = 0; Index < MeshComponents.Num(); ++Index)
	{
		UDynamicMeshComponent* Component = MeshComponents[Index];
		const UE::Geometry::FDynamicMesh3* Mesh = IsValid(Component) ? Component->GetMesh() : nullptr;
		if (!Mesh || !MeshTrees.IsValidIndex(Index) || !MeshTrees[Index])
		{
			continue;
		}

		const UE::Geometry::FTransformSRT3d Transform(Component->GetComponentTransform());
		const FRay LocalRay = Transform.InverseTransformRay(InRay);
		UE::Geometry::IMeshSpatial::FQueryOptions Options;
		Options.TriangleFilterF = [Mesh, &LocalRay](int32 TriangleID)
		{
			return Mesh->GetTriNormal(TriangleID).Dot(LocalRay.Direction) < 0;
		};

		double HitDistance = 0;
		int32 TriangleID = INDEX_NONE;
		FVector BarycentricCoordinates;
		if (!MeshTrees[Index]->FindNearestHitTriangle(LocalRay, HitDistance, TriangleID, BarycentricCoordinates, Options))
		{
			continue;
		}

		UE::Geometry::FTriangle3d Triangle;
		Mesh->GetTriVertices(TriangleID, Triangle.V[0], Triangle.V[1], Triangle.V[2]);
		UE::Geometry::FIntrRay3Triangle3d Intersection(LocalRay, Triangle);
		if (!Intersection.Find())
		{
			continue;
		}

		const FVector WorldPosition = Transform.TransformPosition(LocalRay.PointAt(Intersection.RayParameter));
		const double WorldDistance = FVector::Dist(InRay.Origin, WorldPosition);
		if (WorldDistance >= NearestDistance)
		{
			continue;
		}

		NearestDistance = WorldDistance;
		OutHitResult.ComponentIndex = Index;
		OutHitResult.SourceAsset = SourceAssets[Index];
		OutHitResult.BarycentricCoordinates = BarycentricCoordinates;
		OutHitResult.HitResult = FHitResult(PreviewActor, Component, WorldPosition,
			Transform.TransformNormal(Triangle.Normal()).GetSafeNormal());
		OutHitResult.HitResult.bBlockingHit = true;
		OutHitResult.HitResult.Location = WorldPosition;
		OutHitResult.HitResult.ImpactPoint = WorldPosition;
		OutHitResult.HitResult.ImpactNormal = OutHitResult.HitResult.Normal;
		OutHitResult.HitResult.Distance = WorldDistance;
		OutHitResult.HitResult.FaceIndex = TriangleID;
		OutHitResult.HitResult.TraceStart = InRay.Origin;
		OutHitResult.HitResult.TraceEnd = WorldPosition;
		OutHitResult.VertexID = INDEX_NONE;

		if (bSelectClosestVertex)
		{
			const UE::Geometry::FIndex3i Vertices = Mesh->GetTriangle(TriangleID);
			double NearestVertexDistanceSquared = TNumericLimits<double>::Max();
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector WorldVertex = Transform.TransformPosition(Triangle.V[Corner]);
				const double DistanceSquared = FVector::DistSquared(WorldPosition, WorldVertex);
				if (DistanceSquared < NearestVertexDistanceSquared)
				{
					NearestVertexDistanceSquared = DistanceSquared;
					OutHitResult.VertexID = Vertices[Corner];
				}
			}
		}
	}

	return OutHitResult.ComponentIndex != INDEX_NONE;
}
