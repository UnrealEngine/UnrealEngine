// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeMeshBundleNode.generated.h"

#define UE_API INTERCHANGENODES_API

/**
 * This node represents a collection of UInterchangeMeshNode UIDs, each associated with N transforms.
 *
 * This is currently used in the context of collaping, where the transforms represent collapsed instances of the corresponding
 * mesh nodes, and the whole MeshBundle is converted into a single static mesh. In this case, the transforms are relative to 
 * the "collapsing root".
 */
UCLASS(MinimalAPI, BlueprintType)
class UInterchangeMeshBundleNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:

	UE_API UInterchangeMeshBundleNode();

	UE_API virtual void Serialize(FArchive& Ar) override;

	UE_API virtual FString GetTypeName() const override;
	UE_API virtual FName GetIconName() const override;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API bool AddMeshNodeTransform(const FString& MeshNodeUid, const FTransform& Transform);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API bool AddMeshNodeTransforms(const FString& MeshNodeUid, const TArray<FTransform>& Transforms);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API bool GetMeshNodeUids(TArray<FString>& OutMeshNodeUids) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API bool GetMeshNodeTransforms(const FString& MeshNodeUid, TArray<FTransform>& OutNodeTransforms) const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API bool RemoveMeshNodeUid(const FString& MeshLODNodeUid);

	UFUNCTION(BlueprintCallable, Category = "Interchange | Scene | Component | MeshBundle")
	UE_API void ResetMeshNodeUids();

public:
	// Separate C++ only functions as the signature is not valid for a UFUNCTION
	UE_API void GetAllMeshNodesAndTransforms(TMap<FString, TArray<FTransform>>& OutMeshNodeToTransforms) const;
	UE_API void SetAllMeshNodesAndTransforms(const TMap<FString, TArray<FTransform>>& InMeshNodeToTransforms);

private:
	UE::Interchange::TMapAttributeHelper<FString, TArray<FTransform>> MeshNodeToTransforms;
};

#undef UE_API
