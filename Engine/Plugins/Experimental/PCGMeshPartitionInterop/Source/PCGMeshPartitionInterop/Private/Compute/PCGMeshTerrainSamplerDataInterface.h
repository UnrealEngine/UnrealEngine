// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PCGMeshTerrainSamplerCommon.h"
#include "Compute/DataInterfaces/PCGComputeDataInterface.h"

#include "PixelFormat.h"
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
	/** Channel texture of one section, resolved and streamed on the game thread over several polls. */
	struct FSectionChannels
	{
		TObjectPtr<UTexture> Texture;

		/** Slice of Texture holding each requested channel, INDEX_NONE where the section does not have it. */
		TArray<int32> Slices;
		FTextureRHIRef TextureRHI;
		bool bPinnedMips = false;
		bool bPrevForceMipsResident = false;
	};

	/** Copies one channel slice of a section's channel texture into the combined channel array. */
	struct FChannelCopy
	{
		FTextureRHIRef Source;
		uint32 SourceSlice = 0;
		uint32 DestSlice = 0;
	};

	struct FShaderData
	{
		FSamplerLayout Layout;
		int32 ChannelUVAttributeId = INDEX_NONE;
		int32 SurfaceNormalAttributeId = INDEX_NONE;
		uint32 NumChannels = 0;
		uint32 NumSampledSections = 0;

		/**
		 * Table of uint32 values packed back to back and uploaded as one ByteAddressBuffer.
		 *
		 * Table                Values                                 Contents                                         Starts at
		 * Section layouts      PackedSectionLayoutStride per section  Fields listed at PackedSectionLayoutStride       0
		 * Sampled sections     2 per sampled section                  Section index, first output point                SampledSectionsOffset
		 * Channel attributes   1 per channel                          Output attribute ID                              ChannelAttributesOffset
		 * Channel slices       1 per section and channel              Combined array slice, or 0xffffffff when absent  ChannelSlicesOffset
		 * Channel resolutions  2 per section                          Channel texture resolution as floats             ChannelResolutionsOffset
		 */
		TArray<uint32> PackedSectionInfo;

		// The offsets count uint32s, not bytes.
		uint32 SampledSectionsOffset = 0;
		uint32 ChannelAttributesOffset = 0;
		uint32 ChannelSlicesOffset = 0;
		uint32 ChannelResolutionsOffset = 0;

		/** Every section's channels are copied into the low corner of their own slices of one array of this resolution. */
		FIntPoint CombinedChannelResolution = FIntPoint(1, 1);
		EPixelFormat CombinedChannelFormat = PF_Unknown;
		TArray<FChannelCopy> ChannelCopies;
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

/** Resolves terrain channels and streams the channel textures of every section for one compute graph execution. */
UCLASS()
class UPCGMeshTerrainSamplerDataProvider : public UPCGComputeDataProvider
{
	GENERATED_BODY()

public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	virtual bool PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool ShouldExecute(const UPCGDataBinding* InBinding) const override;
	virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override;
	virtual void BeginDestroy() override;

private:
	friend class FPCGMeshTerrainSamplerDataProviderProxy;

	static bool InitializeChannels(const FPCGContext* InContext, const UPCGMeshTerrainSamplerSettings* InSettings, AActor* InActor, PCGMeshTerrainSampler::FSectionChannels& OutChannels);

	/** Channels that cannot be sampled still get their output attributes, written as zero. Also releases the channel texture and its mip residency pin. */
	static void DisableChannels(PCGMeshTerrainSampler::FSectionChannels& InOutChannels);

	/** Assigns combined array slices to the resolved channels and lists the copies that fill them. */
	void BuildChannelCopies(const FPCGContext* InContext, const UPCGMeshTerrainSamplerSettings* InSettings);

	PCGMeshTerrainSampler::FShaderData Data;

	/** Sections with selected tiles, in output point order. Only these resolve and stream channel textures. */
	TArray<PCGMeshTerrainSampler::FSampledSection> SampledSections;

	/** One per section of the layout. */
	TArray<PCGMeshTerrainSampler::FSectionChannels> SectionChannels;

	/** Combined array slice of each (section, channel) pair, INDEX_NONE where absent. */
	TArray<int32> CombinedSlices;

	bool bHasLayout = false;
	bool bChannelsInitialized = false;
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
	FRDGTextureRef ChannelTextureRDG = nullptr;
	FRDGBufferSRVRef PackedSectionInfoSRV = nullptr;
};
}
