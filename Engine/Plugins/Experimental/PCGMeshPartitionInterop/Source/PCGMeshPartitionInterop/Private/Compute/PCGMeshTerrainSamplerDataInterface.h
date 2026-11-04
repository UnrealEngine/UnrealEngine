// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "Containers/Array.h"

#include "PCGMeshTerrainSamplerDataInterface.generated.h"

class AActor;
class UTexture;
struct FPCGContext;

namespace UE::MeshPartition
{

class FPCGMeshTerrainSamplerDataInterfaceParameters;
class UPCGMeshTerrainSamplerSettings;

namespace PCGMeshTerrainSampler
{
	struct FShaderData
	{
		FSectionLayout Layout;
		int32 ChannelUVAttributeId = INDEX_NONE;
		int32 SurfaceNormalAttributeId = INDEX_NONE;
		/** Pairs of texture-array slice and graph attribute ID. */
		TArray<uint32> ChannelAttributes;
	};
}

UCLASS()
class UPCGMeshTerrainSamplerDataInterface : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	virtual const TCHAR* GetClassName() const override;
	virtual void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	virtual void GetShaderParameters(const TCHAR* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	virtual void GetHLSL(FString& OutHLSL, const FString& InDataInterfaceName) const override;
	virtual UComputeDataProvider* CreateDataProvider() const override;
};

/** Resolves terrain channels and streams the channel texture for one compute graph execution. */
UCLASS()
class UPCGMeshTerrainSamplerDataProvider : public UPCGComputeDataProvider
{
	GENERATED_BODY()

public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	virtual bool PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override;
	virtual void BeginDestroy() override;

private:
	friend class FPCGMeshTerrainSamplerDataProviderProxy;

	bool InitializeChannels(const FPCGContext* Context, const UPCGMeshTerrainSamplerSettings* Settings, AActor* Actor);

	/** Channels that cannot be sampled still get their output attributes, written as zero. Also releases the channel texture and its mip residency pin. */
	void DisableChannels(int32 NumChannels);

	PCGMeshTerrainSampler::FShaderData Data;
	TObjectPtr<UTexture> ChannelTexture;
	TArray<int32> ChannelSlices;
	FTextureRHIRef ChannelTextureRHI = nullptr;
	bool bHasLayout = false;
	bool bChannelsInitialized = false;
	bool bPinnedChannelMips = false;
	bool bPrevChannelForceMipsResident = false;
	bool bComplete = false;
};

class FPCGMeshTerrainSamplerDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	explicit FPCGMeshTerrainSamplerDataProviderProxy(const UPCGMeshTerrainSamplerDataProvider& Provider);

	virtual bool IsValid(const FValidationData& InValidationData) const override;
	virtual void AllocateResources(FRDGBuilder& GraphBuilder, const FAllocationData& InAllocationData) override;
	virtual void GatherDispatchData(const FDispatchData& InDispatchData) override;

private:
	using FParameters = FPCGMeshTerrainSamplerDataInterfaceParameters;

	PCGMeshTerrainSampler::FShaderData Data;
	FTextureRHIRef ChannelTexture = nullptr;
	FRDGTextureRef ChannelTextureRDG = nullptr;
	FRDGBufferSRVRef ChannelAttributesSRV = nullptr;
};
}
