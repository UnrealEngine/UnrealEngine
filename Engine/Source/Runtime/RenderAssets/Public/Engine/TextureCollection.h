// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DataAsset.h"
#include "IndirectVirtualTextureDefinitions.h"
#include "RenderResource.h"
#include "VirtualTexturing.h"
#include "TextureCollection.generated.h"

#define UE_API RENDERASSETS_API

class FTextureResource;
class UTexture;
class UTextureCollection;

struct FTextureCollectionResource : public FRenderResource
{
	UE_API FTextureCollectionResource(UTextureCollection* InParent);

	/** The packed uniform of a virtual collection. False if this is not one. */
	UE_API virtual bool GetVirtualPackedUniform(UE::HLSL::FIndirectVirtualTextureUniform& OutUniform) const;

	/** The buffer, page table and physical texture of a virtual collection. False if this is not one. */
	UE_API virtual bool GetVirtualResources(FRHIShaderResourceView*& OutCollection, FRHITexture*& OutPageTable, FRHIShaderResourceView*& OutPhysicalTexture) const;

	/** The producer of a virtual collection. False if this is not one. */
	UE_API virtual bool GetVirtualProducerHandle(FVirtualTextureProducerHandle& OutHandle) const;

	/** Is this a bindless collection? */
	bool bIsBindless = false;

	/** Name of the parent collection */
	FName CollectionName;
};

struct FBindlessTextureCollectionResource : public FTextureCollectionResource
{
	UE_API FBindlessTextureCollectionResource(UTextureCollection* InParent);
	virtual ~FBindlessTextureCollectionResource() override = default;

	// FRenderResource Interface
	UE_API virtual void InitRHI(FRHICommandListBase& RHICmdList) final;
	UE_API virtual void ReleaseRHI() final;
	// ~FRenderResource

	FRHIResourceCollection* GetResourceCollectionRHI() const
	{
		check(ResourceCollectionRHI);
		return ResourceCollectionRHI.GetReference();
	}

private:
	TArray<FTextureResource*> InputTextureResources;
	FRHIResourceCollectionRef ResourceCollectionRHI;
};

/** What UTextureCollection needs from the layers above RenderAssets. Registered with UTextureCollection::SetHost. */
class ITextureCollectionHost
{
public:
	/** The texture that stands in for empty entries. */
	virtual UTexture* GetDefaultTexture() = 0;

#if WITH_EDITOR
	/** Recompiles the materials that use Collection. */
	virtual void NotifyMaterials(UTextureCollection& Collection) = 0;
#endif

protected:
	~ITextureCollectionHost() = default;
};

UCLASS(MinimalAPI, Experimental)
class UTextureCollection : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category=TextureCollection)
	TArray<TObjectPtr<UTexture>> Textures;

	//~ Begin UObject Interface.
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	UE_API virtual void PostLoad() override;
	//~ End UObject Interface.

	UE_API void SetResource(FTextureCollectionResource* InResource);
	UE_API FTextureCollectionResource* GetResource() const;
	UE_API FTextureCollectionResource* GetResource();

	UE_API virtual FTextureCollectionResource* CreateResource();
	UE_API void ReleaseResource();
	UE_API void UpdateResource(bool bNotifyMaterials = true);

	virtual bool IsVirtualCollection() const { return false; }

	UE_API static void SetHost(ITextureCollectionHost* Host);

protected:
#if WITH_EDITOR
	UE_API void NotifyMaterials();
#endif

	FTextureCollectionResource* PrivateResource = nullptr;
	FTextureCollectionResource* PrivateResourceRenderThread = nullptr;
};

#undef UE_API
