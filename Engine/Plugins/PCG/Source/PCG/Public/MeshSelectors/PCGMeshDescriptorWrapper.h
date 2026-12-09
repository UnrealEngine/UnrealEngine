// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSelectors/PCGISMDescriptor.h"
#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "Containers/ArrayView.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StructOpsTypeTraits.h"

#include "PCGMeshDescriptorWrapper.generated.h"

class UMaterialInterface;
struct FAssetData;
class UTransformProviderData;

USTRUCT(meta = (Hidden))
struct FPCGMeshDescriptorWrapperBase
{
	GENERATED_BODY()

	virtual ~FPCGMeshDescriptorWrapperBase() = default;

	/** Mesh asset referenced by this descriptor. */
	virtual TSoftObjectPtr<UObject> GetMesh() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMesh, return {};);

	virtual FSoftObjectPath GetMeshPath() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMeshPath, return FSoftObjectPath(););
	virtual void SetMeshPath(const FSoftObjectPath& InMeshPath) PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::SetMeshPath, );

	virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetOverrideMaterials, static TArray<TSoftObjectPtr<UMaterialInterface>> Empty; return Empty;);
	virtual void SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials) PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::SetOverrideMaterials, );

	virtual bool GetReverseCulling() const { return false; }
	virtual void SetReverseCulling(bool bInReverseCulling) {}

	/*** Whether mirrored instances need a component of their own. */
	virtual bool NeedsSeparateComponentForMirroredInstances() const { return false; }

	/** Fixes up the descriptor after load. Needed because FBodyInstance rebuilds its response container from the serialized array. */
	virtual void PostLoadFixup(UObject* Owner) PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::PostLoadFixup, );

	/** Descriptor property the mesh attribute writes through. */
	virtual FName GetMeshPropertyName() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMeshPropertyName, return NAME_None;);

	/** Asset class the mesh property accepts, or nullptr when it cannot be resolved. */
	PCG_API UClass* GetMeshAssetClass() const;

#if WITH_EDITOR
	/** Whether this descriptor can spawn the mesh asset, beyond being of the mesh asset class. */
	virtual bool IsMeshAssetSupported(const FAssetData& InAssetData) const { return true; }
#endif // WITH_EDITOR

	virtual const UScriptStruct* GetDescriptorStruct() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetDescriptorStruct, return nullptr;);
	virtual void* GetMutableDescriptorPtr() PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMutableDescriptorPtr, return nullptr;);

	/** Local bounds of the mesh asset after loading and compilation have completed. */
	virtual FBox GetMeshBounds() const PURE_VIRTUAL(FPCGMeshDescriptorWrapperBase::GetMeshBounds, return FBox(ForceInit););

	/** Every asset the descriptor resolves at spawn time. */
	PCG_API virtual void GetAssetsToLoad(TArray<FSoftObjectPath>& OutPaths) const;

	/** Transform provider referenced by this descriptor, or an empty pointer for mesh families that do not animate. */
	virtual TSoftObjectPtr<UTransformProviderData> GetTransformProvider() const { return {}; }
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
	PCG_API virtual TSoftObjectPtr<UObject> GetMesh() const override;
	PCG_API virtual FSoftObjectPath GetMeshPath() const override;
	PCG_API virtual void SetMeshPath(const FSoftObjectPath& InMeshPath) override;
	PCG_API virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const override;
	PCG_API virtual void SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials) override;
	PCG_API virtual bool GetReverseCulling() const override;
	PCG_API virtual void SetReverseCulling(bool bInReverseCulling) override;
	virtual bool NeedsSeparateComponentForMirroredInstances() const override { return true; }
	virtual void PostLoadFixup(UObject* Owner) override { Descriptor.PostLoadFixup(Owner); }
	virtual FName GetMeshPropertyName() const override { return GET_MEMBER_NAME_CHECKED(FPCGSoftISMComponentDescriptor, StaticMesh); }
	virtual const UScriptStruct* GetDescriptorStruct() const override { return FPCGSoftISMComponentDescriptor::StaticStruct(); }
	virtual void* GetMutableDescriptorPtr() override { return &Descriptor; }
	PCG_API virtual FBox GetMeshBounds() const override;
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
	PCG_API virtual TSoftObjectPtr<UObject> GetMesh() const override;
	PCG_API virtual FSoftObjectPath GetMeshPath() const override;
	PCG_API virtual void SetMeshPath(const FSoftObjectPath& InMeshPath) override;
	PCG_API virtual const TArray<TSoftObjectPtr<UMaterialInterface>>& GetOverrideMaterials() const override;
	PCG_API virtual void SetOverrideMaterials(TConstArrayView<TSoftObjectPtr<UMaterialInterface>> InOverrideMaterials) override;
	virtual void PostLoadFixup(UObject* Owner) override { Descriptor.PostLoadFixup(Owner); }
	virtual FName GetMeshPropertyName() const override { return GET_MEMBER_NAME_CHECKED(FPCGSoftSkinnedMeshComponentDescriptor, SkinnedAsset); }
	virtual const UScriptStruct* GetDescriptorStruct() const override { return FPCGSoftSkinnedMeshComponentDescriptor::StaticStruct(); }
	virtual void* GetMutableDescriptorPtr() override { return &Descriptor; }
	PCG_API virtual FBox GetMeshBounds() const override;
	PCG_API virtual void GetAssetsToLoad(TArray<FSoftObjectPath>& OutPaths) const override;
	PCG_API virtual TSoftObjectPtr<UTransformProviderData> GetTransformProvider() const override;
	// ~End FPCGMeshDescriptorWrapperBase interface

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftSkinnedMeshComponentDescriptor Descriptor;
};

