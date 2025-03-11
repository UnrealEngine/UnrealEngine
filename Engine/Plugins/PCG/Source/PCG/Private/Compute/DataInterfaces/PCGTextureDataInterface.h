// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeDataProvider.h"
#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "Data/PCGTextureData.h"

#include "RHIResources.h"

#include "PCGTextureDataInterface.generated.h"

class FPCGTextureDataInterfaceParameters;
class UPCGBaseTextureData;

namespace PCGTextureDataInterfaceConstants
{
	/**
	 * The maximum number of textures which can be bound to a PCGTextureDataInterface.
	 * We can't use full bindless on all platforms, so fallback to emulating.
	 * If you change this number, make sure update PCGTextureDataInterface.ush as well.
	 */
	constexpr uint32 MAX_NUM_BINDINGS = 8;
}

struct FPCGTextureBindingInfo
{
	FPCGTextureBindingInfo(const UPCGBaseTextureData* InTextureData);
	bool operator==(const FPCGTextureBindingInfo& Other) const;

	EPCGTextureResourceType ResourceType = EPCGTextureResourceType::TextureObject;
	FTextureRHIRef Texture = nullptr;
	TRefCountPtr<IPooledRenderTarget> ExportedTexture = nullptr;
	bool bIsTextureArray = false;

	// @todo_pcg: Filter and TextureBounds could potentially be independent of the texture binding, and queried via lookup from the texture info buffer instead.
	EPCGTextureFilter Filter = EPCGTextureFilter::Bilinear;
	FBox TextureBounds = FBox(EForceInit::ForceInit);
};

struct FPCGTextureInfo
{
	int BindingIndex = 0;
	int SliceIndex = 0;
};

/** Data Interface allowing sampling of a texture. */
UCLASS(ClassGroup = (Procedural))
class UPCGTextureDataInterface : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGTexture"); }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	void GetDefines(FComputeKernelDefinitionSet& OutDefinitionSet) const override;
	void GetPermutations(FComputeKernelPermutationVector& OutPermutationVector) const override;
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface

private:
	static TCHAR const* TemplateFilePath;
};

/** Compute Framework Data Provider for reading a texture. */
UCLASS()
class UPCGTextureDataProvider : public UComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual void Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask) override;
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

	TArray<FPCGTextureBindingInfo> BindingInfos;
	TArray<FPCGTextureInfo> TextureInfos;
};

class FPCGTextureDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	FPCGTextureDataProviderProxy(const TArray<FPCGTextureBindingInfo>& InBindingInfos, const TArray<FPCGTextureInfo>& InTextureInfos)
		: BindingInfos(InBindingInfos)
		, TextureInfos(InTextureInfos)
	{}

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void GatherPermutations(FPermutationData& InOutPermutationData) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	//~ End FComputeDataProviderRenderProxy Interface

	void CreateTextureSRVs(FRDGBuilder& GraphBuilder);
	void PackTextureInfos(FRDGBuilder& GraphBuilder);

protected:
	FRDGTextureRef CreateDummyTexture(FRDGBuilder& GraphBuilder);
	FRDGTextureRef CreateDummyTextureArray(FRDGBuilder& GraphBuilder);

protected:
	using FParameters = FPCGTextureDataInterfaceParameters;

	TArray<FPCGTextureBindingInfo> BindingInfos;
	TArray<FPCGTextureInfo> TextureInfos;

	FRDGTextureSRVRef TextureSRV[PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS];
	FRDGTextureSRVRef TextureArraySRV[PCGTextureDataInterfaceConstants::MAX_NUM_BINDINGS];
	FRDGBufferSRVRef TextureInfosBufferSRV = nullptr;
};
