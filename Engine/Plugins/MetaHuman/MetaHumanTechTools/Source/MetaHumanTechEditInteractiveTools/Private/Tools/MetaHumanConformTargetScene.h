// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Engine/HitResult.h"
#include "Math/Ray.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "MetaHumanConformTargetScene.generated.h"

class AInternalToolFrameworkActor;
class UDynamicMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UWorld;
namespace UE::Geometry { class FDynamicMesh3; }
namespace UE::MetaHuman::TargetPreview { struct FPreparedMesh; struct FBuildResult; }

/** The nearest target triangle, with an optional closest dynamic-mesh vertex on that triangle. */
struct FMetaHumanConformTargetHitResult
{
	FHitResult HitResult;
	FVector BarycentricCoordinates = FVector::ZeroVector;
	int32 ComponentIndex = INDEX_NONE;
	int32 VertexID = INDEX_NONE;
	UObject* SourceAsset = nullptr;
};

/** Renderable conform targets and matching spatial data in the editing world. */
UCLASS()
class UMetaHumanConformTargetScene : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UWorld* InWorld);
	void Shutdown();
	void ClearTargetMeshes();

	void RemoveSlot(FName InSlot);
	void ReplaceSlot(FName InSlot, UObject* InAsset, UMaterialInterface* InMaterial,
		const UE::MetaHuman::TargetPreview::FBuildResult& InResult);
	/** Also accepts generated geometry, so callers need not own a mesh asset. */
	bool AddTargetMesh(UE::Geometry::FDynamicMesh3&& InMesh, UObject* InSourceAsset = nullptr,
		UMaterialInterface* InPreviewMaterial = nullptr, FName InSlot = NAME_None,
		TSharedPtr<const UE::MetaHuman::TargetPreview::FPreparedMesh, ESPMode::ThreadSafe> InPrepared = nullptr);

	bool HitTestMesh(const FRay& InRay, bool bSelectClosestVertex, FMetaHumanConformTargetHitResult& OutHitResult) const;
	FBox GetTargetMeshBounds() const;
	void SetMeshLocation(const FVector& InLocation);
	void SetMeshTransform(const FTransform& InTransform);

	/** Switches between source materials and parameterized preview materials. */
	void SetTargetMaterialsFromMeshes();
	/** A null override uses each mesh's supplied preview material, falling back to its source materials. */
	bool SetTargetTranslucentMaterial(UMaterialInterface* InOverrideMaterial = nullptr);
	void SetMaterialOpacity(float InOpacity);
	void SetMaterialColor(const FLinearColor& InColor);
	void SetMeshDepthOffset(float InDepthOffset);

private:
	void ApplyMaterialToComponent(int32 InComponentIndex);

	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> PreviewActor;

	UPROPERTY()
	TArray<TObjectPtr<UDynamicMeshComponent>> MeshComponents;

	UPROPERTY()
	TArray<TObjectPtr<UObject>> SourceAssets;

	/** One optional preview material per component, independent of the mesh's purpose. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> TargetPreviewMaterials;

	/** Only instances created for the preview material are changed by the display controls. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> PreviewMaterialInstances;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> OverridePreviewMaterial;

	/** Trees refer to immutable prepared geometry with the same topology as the component copy. */
	TArray<const UE::Geometry::FDynamicMeshAABBTree3*> MeshTrees;
	TArray<TSharedPtr<const UE::MetaHuman::TargetPreview::FPreparedMesh, ESPMode::ThreadSafe>> PreparedMeshes;
	TArray<FName> SlotKeys;

	FTransform MeshTransform = FTransform::Identity;
	bool bUsePreviewMaterial = false;
	float MaterialOpacity = 1.0f;
	FLinearColor MaterialColor = FLinearColor(0.3f, 0.4f, 1.0f, 1.0f);
	float MeshDepthOffset = 0.0f;
};
