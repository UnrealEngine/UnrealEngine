// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "UAFMeshTransformComponent.generated.h"

class URigVMWorldTransformDataSource;
class USceneComponent;

#define UE_API UAF_API

// UAF module-instance component holding the bound mesh's world transform.
USTRUCT()
struct FUAFMeshTransformComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	UE_API void SetMeshTransform(const FTransform& InMeshTransform);
	const FTransform& GetMeshTransform() const { return MeshTransform; }

	// Subscribe to InMeshComponent's TransformUpdated; safe to call again to rebind.
	UE_API void BindToMeshComponent(USceneComponent* InMeshComponent);

	// Lazily allocates a data source mirroring MeshTransform.
	UE_API URigVMWorldTransformDataSource* GetWorldTransformDataSource();

private:
	UPROPERTY(Transient)
	FTransform MeshTransform = FTransform::Identity;

	UPROPERTY(Transient)
	TObjectPtr<URigVMWorldTransformDataSource> WorldTransformDataSource = nullptr;

	FDelegateHandle TransformUpdatedHandle;
	TWeakObjectPtr<USceneComponent> BoundMeshComponent;
};

#undef UE_API
