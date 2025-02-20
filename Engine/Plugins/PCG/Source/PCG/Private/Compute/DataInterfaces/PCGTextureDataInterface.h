// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComputeFramework/ComputeDataProvider.h"
#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "Data/PCGTextureData.h"

#include "RHIResources.h"

#include "PCGTextureDataInterface.generated.h"

class FPCGTextureDataInterfaceParameters;

namespace PCGTextureDataInterfaceConstants
{
	/**
	 * The maximum number of textures which can be bound to a PCGTextureDataInterface.
	 * If you change this number, make sure update PCGTextureDataInterface.ush as well.
	 */
	constexpr uint32 MAX_NUM_TEXTURES = 8;
}

struct FPCGInputTextureInfo
{
	EPCGTextureResourceType ResourceType = EPCGTextureResourceType::TextureObject;
	FTextureRHIRef Texture = nullptr;
	TRefCountPtr<IPooledRenderTarget> ExportedTexture = nullptr;
	EPCGTextureFilter Filter = EPCGTextureFilter::Bilinear;
	FBox TextureBounds = FBox(EForceInit::ForceInit);
	int SliceIndex = 0;
	bool bIsTextureArray = false;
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

	TArray<FPCGInputTextureInfo> TextureInfos;
};

class FPCGTextureDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	FPCGTextureDataProviderProxy(const TArray<FPCGInputTextureInfo>& InTextureInfos)
		: TextureInfos(InTextureInfos)
	{}

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGTextureDataInterfaceParameters;

	TArray<FPCGInputTextureInfo> TextureInfos;

	FRDGTextureSRVRef TextureSRV[PCGTextureDataInterfaceConstants::MAX_NUM_TEXTURES];
};
