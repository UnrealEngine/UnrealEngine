// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGISMDescriptor.h"
#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "UObject/StructOpsTypeTraits.h"

#include "PCGMeshDescriptorWrapper.generated.h"

USTRUCT(meta = (Hidden))
struct FPCGMeshDescriptorWrapperBase
{
	GENERATED_BODY()

	virtual ~FPCGMeshDescriptorWrapperBase() = default;

	virtual FSoftObjectPath GetMeshPath() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMeshPath, return FSoftObjectPath(););

	virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetOverrideMaterials, static TArray<TSoftObjectPtr<UMaterialInterface>> Empty; return Empty;);
};

template<>
struct TStructOpsTypeTraits<FPCGMeshDescriptorWrapperBase> : public TStructOpsTypeTraitsBase2<FPCGMeshDescriptorWrapperBase>
{
	enum
	{
		WithPureVirtual = true,
	};
};

USTRUCT(DisplayName = "Static Mesh")
struct FPCGStaticMeshDescriptorWrapper : public FPCGMeshDescriptorWrapperBase
{
	GENERATED_BODY()

	FPCGStaticMeshDescriptorWrapper() = default;

	explicit FPCGStaticMeshDescriptorWrapper(const FPCGSoftISMComponentDescriptor& InDescriptor)
		: Descriptor(InDescriptor)
	{}

	// ~Begin FPCGMeshDescriptorWrapperBase interface
	PCG_API virtual FSoftObjectPath GetMeshPath() const override;
	PCG_API virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const override;
	// ~End FPCGMeshDescriptorWrapperBase interface

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftISMComponentDescriptor Descriptor;
};

USTRUCT(DisplayName = "Skinned Mesh")
struct FPCGSkinnedMeshDescriptorWrapper : public FPCGMeshDescriptorWrapperBase
{
	GENERATED_BODY()

	FPCGSkinnedMeshDescriptorWrapper() = default;

	explicit FPCGSkinnedMeshDescriptorWrapper(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor)
		: Descriptor(InDescriptor)
	{}

	// ~Begin FPCGMeshDescriptorWrapperBase interface
	PCG_API virtual FSoftObjectPath GetMeshPath() const override;
	PCG_API virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const override;
	// ~End FPCGMeshDescriptorWrapperBase interface

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftSkinnedMeshComponentDescriptor Descriptor;
};
