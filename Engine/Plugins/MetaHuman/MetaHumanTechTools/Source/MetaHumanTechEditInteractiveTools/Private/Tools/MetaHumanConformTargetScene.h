// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Engine/HitResult.h"
#include "Math/Ray.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "MetaHumanConformTargetScene.generated.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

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
UCLASS(MinimalAPI)
class UMetaHumanConformTargetScene : public UObject
{
	GENERATED_BODY()

public:
	UE_API void Initialize(UWorld* InWorld);
	UE_API void Shutdown();
	UE_API void ClearTargetMeshes();

	UE_API void RemoveSlot(FName InSlot);
	UE_API void ReplaceSlot(FName InSlot, UObject* InAsset, UMaterialInterface* InMaterial,
		const UE::MetaHuman::TargetPreview::FBuildResult& InResult);
	/** Also accepts generated geometry, so callers need not own a mesh asset. */
	UE_API bool AddTargetMesh(UE::Geometry::FDynamicMesh3&& InMesh, UObject* InSourceAsset = nullptr,
		UMaterialInterface* InPreviewMaterial = nullptr, FName InSlot = NAME_None,
		TSharedPtr<const UE::MetaHuman::TargetPreview::FPreparedMesh, ESPMode::ThreadSafe> InPrepared = nullptr);

	UE_API bool HitTestMesh(const FRay& InRay, bool bSelectClosestVertex, FMetaHumanConformTargetHitResult& OutHitResult) const;
	UE_API FBox GetTargetMeshBounds() const;
	const FTransform& GetMeshTransform() const
	{
		return MeshTransform;
	}
	int32 GetNumTargetMeshes() const
	{
		return MeshComponents.Num();
	}
	UDynamicMeshComponent* GetTargetMeshComponent(int32 Index) const
	{
		return MeshComponents.IsValidIndex(Index) ? MeshComponents[Index].Get() : nullptr;
	}
	UE_API void SetMeshLocation(const FVector& InLocation);
	UE_API void SetMeshTransform(const FTransform& InTransform);

	/** Switches between source materials and parameterized preview materials. */
	UE_API void SetTargetMaterialsFromMeshes();
	/** A null override uses each mesh's supplied preview material, falling back to its source materials. */
	UE_API bool SetTargetTranslucentMaterial(UMaterialInterface* InOverrideMaterial = nullptr);
	UE_API void SetMaterialOpacity(float InOpacity);
	UE_API void SetMaterialColor(const FLinearColor& InColor);
	UE_API void SetMeshDepthOffset(float InDepthOffset);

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

#undef UE_API
