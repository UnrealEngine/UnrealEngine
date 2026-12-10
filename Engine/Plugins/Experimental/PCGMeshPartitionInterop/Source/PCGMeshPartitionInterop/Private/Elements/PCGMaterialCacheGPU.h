// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGElement.h"
#include "PCGPin.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/DataInterfaces/PCGComputeDataInterface.h"
#include "ComputeFramework/ComputeDataProvider.h"
#include "MaterialCache/MaterialCacheAttribute.h"
#include "RenderGraphResources.h"

#include "PCGMaterialCacheGPU.generated.h"

class FPCGMaterialCacheGPUParameters;

namespace UE::MeshPartition
{
	enum class EPCGMaterialCacheGPUKernel : uint8
	{
		Sample,
		UVToSurface,
		Project
	};

	UCLASS()
	class UPCGMaterialCacheGPUKernel : public UPCGComputeKernel
	{
		GENERATED_BODY()

	public:
		virtual TSharedPtr<const FPCGDataCollectionDesc> ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const override;
		virtual int ComputeThreadCount(const UPCGDataBinding* InBinding) const override;
		virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const override;
		virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
		virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;
#if WITH_EDITOR
		virtual FString GetCookedSource(FPCGGPUCompilationContext& InOutContext) const override;
		virtual FString GetEntryPoint() const override { return TEXT("PCGMaterialCacheGPUCS"); }
		virtual void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
		virtual bool UploadInputPinDataToGPU(FName InPinLabel) const override;
#endif // WITH_EDITOR

		EPCGMaterialCacheGPUKernel GetKind() const;

		FMaterialCacheTagLayout GetLayout() const;

		void GetSampledAttributes(TArray<FMaterialCacheAttributeDecl>& OutAttributes) const;

		uint32 GenerateSource(FString& OutSource) const;
	};

	UCLASS()
	class UPCGMaterialCacheGPUDataInterface : public UPCGComputeDataInterface
	{
		GENERATED_BODY()

	public:
		virtual TCHAR const* GetClassName() const override { return TEXT("PCGMaterialCacheGPU"); }
		virtual void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
		virtual void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
		virtual void GetShaderHash(FString& InOutKey) const override;
		virtual void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
		virtual void GetUniformBuffers(TSet<const FShaderParametersMetadata*>& OutUniformBuffers) const override;
		virtual UComputeDataProvider* CreateDataProvider() const override;

		/** Physical layers the kernel reads */
		UPROPERTY()
		uint32 LayerMask = 0;
	};

	UCLASS()
	class UPCGMaterialCacheGPUDataProvider : public UPCGComputeDataProvider
	{
		GENERATED_BODY()

	public:
		virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
		virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
		virtual void Reset() override;

		/** Tag the sections are sampled through */
		FGuid TagGuid;

		/** Layers in the tag */
		int32 LayerCount = 0;

		/** Tag slot per section */
		TArray<uint32> TagOffsets;

		/** Mip level per section */
		TArray<float> MipLevels;

		/** Attribute id of the uv */
		int32 UVAttributeId = INDEX_NONE;

		/** Attribute id of the section index */
		int32 SectionIndexAttributeId = INDEX_NONE;

		/** Attribute id of the hit flag */
		int32 HitAttributeId = INDEX_NONE;

		/** Attribute id per sampled attribute */
		TArray<int32> OutputAttributeIds;

		/** Attribute id of the seed count */
		int32 SeedCountAttributeId = INDEX_NONE;

		/** Attribute id per seed */
		FIntVector4 SeedAttributeIds = FIntVector4(INDEX_NONE);

		/** Attribute id of the seed box minimum */
		int32 SeedBoxMinAttributeId = INDEX_NONE;

		/** Attribute id of the seed box maximum */
		int32 SeedBoxMaxAttributeId = INDEX_NONE;

		/** Solver steps per point */
		uint32 MaxIterations = 0;

		/** Distance tolerance of the solve */
		float Tolerance = 0.0f;

		/** Uv tolerance of the solve */
		float UVTolerance = 0.0f;

		/** Tangent step of the solve's jacobian */
		float StepSize = 0.0f;

		/** Largest step of the solve */
		float MaxStep = 0.0f;

		/** Distance from an unseeded point a solution may land */
		float SeedRadius = 0.0f;
	};

	class FPCGMaterialCacheGPUDataProviderProxy : public FComputeDataProviderRenderProxy
	{
	public:
		explicit FPCGMaterialCacheGPUDataProviderProxy(const UPCGMaterialCacheGPUDataProvider& InProvider);

		virtual bool IsValid(FValidationData const& InValidationData) const override;
		virtual void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
		virtual void GatherDispatchData(FDispatchData const& InDispatchData) override;

	private:
		using FParameters = FPCGMaterialCacheGPUParameters;

		/** Tag the sections are sampled through */
		FGuid TagGuid;

		/** Layers in the tag */
		int32 LayerCount = 0;

		/** Tag slot per section */
		TArray<uint32> TagOffsets;

		/** Mip level per section */
		TArray<float> MipLevels;

		/** Attribute id of the uv */
		int32 UVAttributeId = INDEX_NONE;

		/** Attribute id of the section index */
		int32 SectionIndexAttributeId = INDEX_NONE;

		/** Attribute id of the hit flag */
		int32 HitAttributeId = INDEX_NONE;

		/** Attribute id per sampled attribute */
		TArray<int32> OutputAttributeIds;

		/** Attribute id of the seed count */
		int32 SeedCountAttributeId = INDEX_NONE;

		/** Attribute id per seed */
		FIntVector4 SeedAttributeIds = FIntVector4(INDEX_NONE);

		/** Attribute id of the seed box minimum */
		int32 SeedBoxMinAttributeId = INDEX_NONE;

		/** Attribute id of the seed box maximum */
		int32 SeedBoxMaxAttributeId = INDEX_NONE;

		/** Solver steps per point */
		uint32 MaxIterations = 0;

		/** Distance tolerance of the solve */
		float Tolerance = 0.0f;

		/** Uv tolerance of the solve */
		float UVTolerance = 0.0f;

		/** Tangent step of the solve's jacobian */
		float StepSize = 0.0f;

		/** Largest step of the solve */
		float MaxStep = 0.0f;

		/** Distance from an unseeded point a solution may land */
		float SeedRadius = 0.0f;

		/** Tag slots on the GPU */
		FRDGBufferSRVRef TagOffsetsSRV = nullptr;

		/** Mip levels on the GPU */
		FRDGBufferSRVRef MipLevelsSRV = nullptr;
	};

	class FPCGMaterialCacheGPUOnlyElement : public IPCGElement
	{
	protected:
		virtual bool ExecuteInternal(FPCGContext* InContext) const override;
		virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }
	};

	TArray<FPCGPinProperties> GetPCGMaterialCacheGPUInputPinProperties();

#if WITH_EDITOR
	void CreatePCGMaterialCacheGPUKernel(
		FPCGGPUCompilationContext& InOutContext,
		UObject* InObjectOuter,
		const UPCGSettings* Settings,
		const UPCGNode* Node,
		TArray<UPCGComputeKernel*>& OutKernels,
		TArray<FPCGKernelEdge>& OutEdges
	);
#endif // WITH_EDITOR
}
