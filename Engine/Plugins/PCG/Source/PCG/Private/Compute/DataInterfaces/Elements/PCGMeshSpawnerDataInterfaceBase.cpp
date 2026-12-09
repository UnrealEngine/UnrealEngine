// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGMeshSpawnerDataInterfaceBase.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/Packing/PCGMeshSpawnerPacking.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadataAttribute.h"

#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "SystemTextures.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerDataInterfaceBase)

#define LOCTEXT_NAMESPACE "PCGMeshSpawnerDataInterfaceBase"

void UPCGMeshSpawnerDataInterfaceBase::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetSelectorAttributeId"))
		.AddReturnType(EShaderFundamentalType::Uint); // Attribute id to get mesh path string key from, or invalid if we should use CDF instead.

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetNumAttributes"))
		.AddReturnType(EShaderFundamentalType::Uint); // Num attributes

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetNumPrimitives"))
		.AddReturnType(EShaderFundamentalType::Uint); // Num primitives

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_ShouldApplyBounds"))
		.AddReturnType(EShaderFundamentalType::Bool);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveMeshBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3) // Local bounds min
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveMeshBoundsMax"))
		.AddReturnType(EShaderFundamentalType::Float, 3) // Local bounds max
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetAttributeIdOffsetStride"))
		.AddReturnType(EShaderFundamentalType::Uint, 4)
		.AddParam(EShaderFundamentalType::Uint); // InAttributeIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveStringKey"))
		.AddReturnType(EShaderFundamentalType::Int) // String key
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveId"))
		.AddReturnType(EShaderFundamentalType::Int) // ID in the analysis graph, used for culling cell lookups.
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveIndexFromPrimitiveId"))
		.AddReturnType(EShaderFundamentalType::Uint) // Primitive index
		.AddParam(EShaderFundamentalType::Int); // InPrimitiveId

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveIndexFromStringKey"))
		.AddReturnType(EShaderFundamentalType::Uint) // Primitive index
		.AddParam(EShaderFundamentalType::Int); // InStringKey

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveSelectionCDF"))
		.AddReturnType(EShaderFundamentalType::Float) // CDF value
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetSelectedMeshAttributeId"))
		.AddReturnType(EShaderFundamentalType::Uint); // Attribute id to output mesh path string key to

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetNumCullingCells"))
		.AddReturnType(EShaderFundamentalType::Int, 3); // Number of culling cells that the primitive volume overlaps, per dimension

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetNumCullingCellsTotal"))
		.AddReturnType(EShaderFundamentalType::Int); // Total number of culling cells that the primitive volume overlaps

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetBucketExtent"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetSequenceIndexAttributeId"))
		.AddReturnType(EShaderFundamentalType::Int); // Attribute id holding each instance's animation sequence index, or invalid when instances do not animate.

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("MeshSpawner_GetPrimitiveAnimationSequenceCount"))
		.AddReturnType(EShaderFundamentalType::Uint) // Animation sequences available to this primitive, zero when it does not animate.
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMeshSpawnerDataInterfaceParameters,)
	SHADER_PARAMETER_ARRAY(FUintVector4, AttributeIdOffsetStrides, [UPCGMeshSpawnerDataInterfaceBase::MAX_ATTRIBUTES])
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int32>, PrimitiveIds)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int32>, PrimitiveStringKeys)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint32>, PrimitiveAnimationSequenceCounts)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector4f>, PrimitiveMeshBoundsMin)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector4f>, PrimitiveMeshBoundsMax)
	SHADER_PARAMETER_SCALAR_ARRAY(float, SelectionCDF, [PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER])
	SHADER_PARAMETER(uint32, NumAttributes)
	SHADER_PARAMETER(uint32, NumPrimitives)
	SHADER_PARAMETER(int32, SelectorAttributeId)
	SHADER_PARAMETER(int32, SelectedMeshAttributeId)
	SHADER_PARAMETER(int32, SequenceIndexAttributeId)
	SHADER_PARAMETER(uint32, ApplyBounds)
	SHADER_PARAMETER(FIntVector, NumCullingCells)
	SHADER_PARAMETER(int32, NumCullingCellsTotal)
	SHADER_PARAMETER(FVector3f, BoundsMin)
	SHADER_PARAMETER(float, BucketExtent)
END_SHADER_PARAMETER_STRUCT()

void UPCGMeshSpawnerDataInterfaceBase::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGMeshSpawnerDataInterfaceParameters>(UID);
}

void UPCGMeshSpawnerDataInterfaceBase::GetShaderHash(FString& InOutKey) const
{
	Super::GetShaderHash(InOutKey);

	// The kernel source includes this file; its contents are not covered by the source text hash.
	GetShaderFileHashPlatformInvariant(TEXT("/Plugin/PCG/Private/PCGCullingCellHashKey.ush")).AppendString(InOutKey);
}

void UPCGMeshSpawnerDataInterfaceBase::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
		{ TEXT("MaxAttributes"), MAX_ATTRIBUTES },
		{ TEXT("MaxPrimitives"), PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER },
	};

	OutHLSL += FString::Format(TEXT(
		"int {DataInterfaceName}_SelectorAttributeId;\n"
		"uint {DataInterfaceName}_NumAttributes;\n"
		"uint {DataInterfaceName}_NumPrimitives;\n"
		"uint {DataInterfaceName}_ApplyBounds;\n"
		"int {DataInterfaceName}_SelectedMeshAttributeId;\n"
		"int {DataInterfaceName}_SequenceIndexAttributeId;\n"
		"uint4 {DataInterfaceName}_AttributeIdOffsetStrides[{MaxAttributes}];\n"
		"int3 {DataInterfaceName}_NumCullingCells;\n"
		"int {DataInterfaceName}_NumCullingCellsTotal;\n"
		"float3 {DataInterfaceName}_BoundsMin;\n"
		"float {DataInterfaceName}_BucketExtent;\n"
		"\n"
		"StructuredBuffer<float4> {DataInterfaceName}_PrimitiveMeshBoundsMin;\n"
		"StructuredBuffer<float4> {DataInterfaceName}_PrimitiveMeshBoundsMax;\n"
		"StructuredBuffer<int> {DataInterfaceName}_PrimitiveIds;\n"
		"StructuredBuffer<int> {DataInterfaceName}_PrimitiveStringKeys;\n"
		"StructuredBuffer<uint> {DataInterfaceName}_PrimitiveAnimationSequenceCounts;\n"
		"DECLARE_SCALAR_ARRAY(float, {DataInterfaceName}_SelectionCDF, {MaxPrimitives});\n"
		"\n"
		"int MeshSpawner_GetSelectorAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_SelectorAttributeId;\n"
		"}\n"
		"\n"
		"uint MeshSpawner_GetNumAttributes_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumAttributes;\n"
		"}\n"
		"\n"
		"uint4 MeshSpawner_GetAttributeIdOffsetStride_{DataInterfaceName}(uint InAttributeIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_AttributeIdOffsetStrides[InAttributeIndex];\n"
		"}\n"
		"\n"
		"uint MeshSpawner_GetNumPrimitives_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumPrimitives;\n"
		"}\n"
		"\n"
		"bool MeshSpawner_ShouldApplyBounds_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_ApplyBounds > 0;\n"
		"}\n"
		"\n"
		"float3 MeshSpawner_GetPrimitiveMeshBoundsMin_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveMeshBoundsMin[InPrimitiveIndex].xyz;\n"
		"}\n"
		"\n"
		"float3 MeshSpawner_GetPrimitiveMeshBoundsMax_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveMeshBoundsMax[InPrimitiveIndex].xyz;\n"
		"}\n"
		"\n"
		"int MeshSpawner_GetPrimitiveStringKey_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveStringKeys[InPrimitiveIndex];\n"
		"}\n"
		"\n"
		"int MeshSpawner_GetPrimitiveId_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveIds[InPrimitiveIndex];\n"
		"}\n"
		"\n"
		"uint MeshSpawner_GetPrimitiveIndexFromPrimitiveId_{DataInterfaceName}(int InPrimitiveId)\n"
		"{\n"
		"	for (uint Index = 0; Index < {DataInterfaceName}_NumPrimitives; ++Index)\n"
		"	{\n"
		"		if ({DataInterfaceName}_PrimitiveIds[Index] == InPrimitiveId)\n"
		"		{\n"
		"			return Index;\n"
		"		}\n"
		"	}\n"
		"	\n"
		"	return (uint)-1;\n"
		"}\n"
		"\n"
		"uint MeshSpawner_GetPrimitiveIndexFromStringKey_{DataInterfaceName}(int InStringKey)\n"
		"{\n"
		"	for (uint Index = 0; Index < {DataInterfaceName}_NumPrimitives; ++Index)\n"
		"	{\n"
		"		if ({DataInterfaceName}_PrimitiveStringKeys[Index] == InStringKey)\n"
		"		{\n"
		"			return Index;\n"
		"		}\n"
		"	}\n"
		"	\n"
		"	return (uint)-1;\n"
		"}\n"
		"\n"
		"float MeshSpawner_GetPrimitiveSelectionCDF_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return GET_SCALAR_ARRAY_ELEMENT({DataInterfaceName}_SelectionCDF, InPrimitiveIndex);\n"
		"}\n"
		"\n"
		"int MeshSpawner_GetSelectedMeshAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_SelectedMeshAttributeId;\n"
		"}\n"
		"\n"
		"int3 MeshSpawner_GetNumCullingCells_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumCullingCells;\n"
		"}\n"
		"\n"
		"int MeshSpawner_GetNumCullingCellsTotal_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumCullingCellsTotal;\n"
		"}\n"
		"\n"
		"float3 MeshSpawner_GetBoundsMin_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BoundsMin;\n"
		"}\n"
		"\n"
		"float MeshSpawner_GetBucketExtent_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BucketExtent;\n"
		"}\n"
		"\n"
		"int MeshSpawner_GetSequenceIndexAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_SequenceIndexAttributeId;\n"
		"}\n"
		"\n"
		"uint MeshSpawner_GetPrimitiveAnimationSequenceCount_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveAnimationSequenceCounts[InPrimitiveIndex];\n"
		"}\n"
	), TemplateArgs);
}

FComputeDataProviderRenderProxy* UPCGMeshSpawnerDataProviderBase::GetRenderProxy()
{
	FPCGMeshSpawnerDataProviderProxy::FParams Params =
	{
		.AttributeIdOffsetStrides = AttributeIdOffsetStrides,
		.SelectionCDF = PrimitiveSelectionCDF,
		.SelectorAttributeId = SelectorAttributeId,
		.SelectedMeshAttributeId = SelectedMeshAttributeId,
		.SequenceIndexAttributeId = SequenceIndexAttributeId,
		.PrimitiveIds = PrimitiveIds,
		.PrimitiveStringKeys = PrimitiveStringKeys,
		.PrimitiveAnimationSequenceCounts = PrimitiveAnimationSequenceCounts,
		.PrimitiveMeshBounds = PrimitiveMeshBounds,
		.NumCullingCells = NumCullingCells,
		.NumCullingCellsTotal = NumCullingCellsTotal,
		.BoundsMin = BoundsMin,
		.CullingCellExtent = CullingCellExtent,
	};

	return new FPCGMeshSpawnerDataProviderProxy(MoveTemp(Params));
}

void UPCGMeshSpawnerDataProviderBase::Reset()
{
	Super::Reset();

	AttributeIdOffsetStrides.Empty();
	PrimitiveIds.Empty();
	PrimitiveStringKeys.Empty();
	PrimitiveAnimationSequenceCounts.Empty();
	PrimitiveMeshBounds.Empty();
	PrimitiveSelectionCDF.Empty();
	SelectorAttributeId = INDEX_NONE;
	SelectedMeshAttributeId = INDEX_NONE;
	SequenceIndexAttributeId = INDEX_NONE;
	AnalysisDataIndex = INDEX_NONE;
	PrimitiveDataIndex = INDEX_NONE;
	bPrimitiveDescriptorsCreated = false;
	CustomFloatCount = 0;
	bRegisteredPrimitives = false;
	bMeshAssetsLoaded = false;
	bPrimitivesSetUp = false;
	NumPrimitivesSetup = 0;
	LoadHandle.Reset();
	NumCullingCells = FIntVector(1, 1, 1);
	NumCullingCellsTotal = 1;
	CullingCellExtent = 0.0f;
	BoundsMin = FVector3f::ZeroVector;
	CellHashTableSize = 0;
}

int32 UPCGMeshSpawnerDataProviderBase::ResolveAttributeId(UPCGDataBinding* InBinding, FName InAttributeName, TConstArrayView<EPCGKernelAttributeType> InAcceptedTypes, bool& bOutAnyPointsPresent) const
{
	bOutAnyPointsPresent = false;

	const TSharedPtr<const FPCGDataCollectionDesc> InputDataDesc = InBinding->GetCachedKernelPinDataDesc(GetProducerKernel(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

	if (!ensure(InputDataDesc))
	{
		return INDEX_NONE;
	}

	for (const FPCGDataDesc& Desc : InputDataDesc->GetDataDescriptions())
	{
		if (Desc.GetElementCount().X <= 0)
		{
			continue;
		}

		bOutAnyPointsPresent = true;

		for (const FPCGKernelAttributeDesc& AttributeDesc : Desc.GetAttributeDescriptions())
		{
			if (AttributeDesc.GetAttributeKey().GetIdentifier().Name == InAttributeName && InAcceptedTypes.Contains(AttributeDesc.GetAttributeKey().GetType()))
			{
				return AttributeDesc.GetAttributeId();
			}
		}
	}

	return INDEX_NONE;
}

void UPCGMeshSpawnerDataProviderBase::ResolveSelectorAttributeId(FPCGContext* InContext, UPCGDataBinding* InBinding, FName InSelectorName,
	TConstArrayView<EPCGKernelAttributeType> InAcceptedTypes)
{
	bool bAnyPointsPresent = false;
	SelectorAttributeId = ResolveAttributeId(InBinding, InSelectorName, InAcceptedTypes, bAnyPointsPresent);

	if (SelectorAttributeId == INDEX_NONE && bAnyPointsPresent)
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, GetProducerKernel()->GetSettings(), FText::Format(
			LOCTEXT("MeshSelectorAttributeNotFound", "Mesh selector attribute '{0}' not found."),
			FText::FromName(InSelectorName)));
	}
}

void UPCGMeshSpawnerDataProviderBase::ValidateAndComputeCustomFloatPacking(FPCGContext* InContext, const TSharedPtr<const FPCGDataCollectionDesc>& InInputDataDesc, TConstArrayView<FPCGAttributePropertyInputSelector> InAttributeSelectors)
{
	const UPCGSettings* Settings = GetProducerKernel()->GetSettings();

	for (const FPCGAttributePropertyInputSelector& AttributeSelector : InAttributeSelectors)
	{
		const FName AttributeName = AttributeSelector.GetAttributeName();

		if (!AttributeSelector.IsBasicAttribute() || AttributeName == PCGMetadataAttributeConstants::LastAttributeName)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings,
				FText::Format(LOCTEXT("OnlyBasicAttributesSupported", "Attribute '{0}' is invalid. GPU instance packer implementation currently only supports basic attributes."), AttributeSelector.GetDisplayText()));
			continue;
		}

		if (AttributeName == NAME_None)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings,
				FText::Format(LOCTEXT("InstanceDataAttributeInvalid", "Invalid instance data attribute specified '{0}'."), FText::FromName(AttributeName)));

			continue;
		}

		if (!InInputDataDesc->ContainsAttributeOnAnyData(AttributeName))
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings,
				FText::Format(LOCTEXT("InstanceDataAttributeNotFound", "Instance data attribute '{0}' not found."), FText::FromName(AttributeName)));

			continue;
		}
	}

	PCGMeshSpawnerPackingHelpers::ComputeCustomFloatPacking(InContext, Settings, InAttributeSelectors, InInputDataDesc, CustomFloatCount, AttributeIdOffsetStrides);
}

FPCGMeshSpawnerDataProviderProxy::FPCGMeshSpawnerDataProviderProxy(FParams&& InParams)
	: AttributeIdOffsetStrides(MoveTemp(InParams.AttributeIdOffsetStrides))
	, SelectionCDF(MoveTemp(InParams.SelectionCDF))
	, SelectorAttributeId(InParams.SelectorAttributeId)
	, SelectedMeshAttributeId(InParams.SelectedMeshAttributeId)
	, SequenceIndexAttributeId(InParams.SequenceIndexAttributeId)
	, PrimitiveIds(MoveTemp(InParams.PrimitiveIds))
	, PrimitiveStringKeys(MoveTemp(InParams.PrimitiveStringKeys))
	, PrimitiveAnimationSequenceCounts(MoveTemp(InParams.PrimitiveAnimationSequenceCounts))
	, NumCullingCells(InParams.NumCullingCells)
	, NumCullingCellsTotal(InParams.NumCullingCellsTotal)
	, CullingCellExtent(InParams.CullingCellExtent)
	, BoundsMin(InParams.BoundsMin)
{
	PrimitiveMeshBoundsMin.Reserve(InParams.PrimitiveMeshBounds.Num());
	PrimitiveMeshBoundsMax.Reserve(InParams.PrimitiveMeshBounds.Num());

	for (const FBox& MeshBounds : InParams.PrimitiveMeshBounds)
	{
		PrimitiveMeshBoundsMin.Add(FVector4f(MeshBounds.Min.X, MeshBounds.Min.Y, MeshBounds.Min.Z, /*Unused*/0.0f));
		PrimitiveMeshBoundsMax.Add(FVector4f(MeshBounds.Max.X, MeshBounds.Max.Y, MeshBounds.Max.Z, /*Unused*/0.0f));
	}
}

bool FPCGMeshSpawnerDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters) && NumCullingCellsTotal > 0;
}

void FPCGMeshSpawnerDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	LLM_SCOPE_BYTAG(PCG);

	if (!PrimitiveIds.IsEmpty())
	{
		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateStructuredDesc(PrimitiveIds.GetTypeSize(), PrimitiveIds.Num());

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("PCGMeshSpawner_PrimitiveIds"));
		PrimitiveIdsBufferSRV = GraphBuilder.CreateSRV(Buffer);

		GraphBuilder.QueueBufferUpload(Buffer, MakeArrayView(PrimitiveIds));
	}
	else
	{
		PrimitiveIdsBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, PrimitiveIds.GetTypeSize())));
	}

	if (!PrimitiveStringKeys.IsEmpty())
	{
		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateStructuredDesc(PrimitiveStringKeys.GetTypeSize(), PrimitiveStringKeys.Num());

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("PCGMeshSpawner_PrimitiveStringKeys"));
		PrimitiveStringKeysBufferSRV = GraphBuilder.CreateSRV(Buffer);

		GraphBuilder.QueueBufferUpload(Buffer, MakeArrayView(PrimitiveStringKeys));
	}
	else
	{
		PrimitiveStringKeysBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, PrimitiveStringKeys.GetTypeSize())));
	}

	if (!PrimitiveAnimationSequenceCounts.IsEmpty())
	{
		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateStructuredDesc(PrimitiveAnimationSequenceCounts.GetTypeSize(), PrimitiveAnimationSequenceCounts.Num());

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("PCGMeshSpawner_PrimitiveAnimationSequenceCounts"));
		PrimitiveAnimationSequenceCountsBufferSRV = GraphBuilder.CreateSRV(Buffer);

		GraphBuilder.QueueBufferUpload(Buffer, MakeArrayView(PrimitiveAnimationSequenceCounts));
	}
	else
	{
		PrimitiveAnimationSequenceCountsBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, PrimitiveAnimationSequenceCounts.GetTypeSize())));
	}

	if (!PrimitiveMeshBoundsMin.IsEmpty())
	{
		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateStructuredDesc(PrimitiveMeshBoundsMin.GetTypeSize(), PrimitiveMeshBoundsMin.Num());

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("PCGMeshSpawner_PrimitiveMeshBoundsMin"));
		PrimitiveMeshBoundsMinBufferSRV = GraphBuilder.CreateSRV(Buffer);

		GraphBuilder.QueueBufferUpload(Buffer, MakeArrayView(PrimitiveMeshBoundsMin));
	}
	else
	{
		PrimitiveMeshBoundsMinBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, PrimitiveMeshBoundsMin.GetTypeSize())));
	}

	if (!PrimitiveMeshBoundsMax.IsEmpty())
	{
		const FRDGBufferDesc BufferDesc = FRDGBufferDesc::CreateStructuredDesc(PrimitiveMeshBoundsMax.GetTypeSize(), PrimitiveMeshBoundsMax.Num());

		FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(BufferDesc, TEXT("PCGMeshSpawner_PrimitiveMeshBoundsMax"));
		PrimitiveMeshBoundsMaxBufferSRV = GraphBuilder.CreateSRV(Buffer);

		GraphBuilder.QueueBufferUpload(Buffer, MakeArrayView(PrimitiveMeshBoundsMax));
	}
	else
	{
		PrimitiveMeshBoundsMaxBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, PrimitiveMeshBoundsMax.GetTypeSize())));
	}
}

void FPCGMeshSpawnerDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];

		Parameters.NumAttributes = AttributeIdOffsetStrides.Num();
		Parameters.NumPrimitives = SelectionCDF.Num();
		Parameters.SelectorAttributeId = SelectorAttributeId;
		Parameters.SelectedMeshAttributeId = SelectedMeshAttributeId;
		Parameters.NumCullingCells = NumCullingCells;
		Parameters.NumCullingCellsTotal = NumCullingCellsTotal;
		Parameters.BoundsMin = BoundsMin;
		Parameters.BucketExtent = CullingCellExtent;

		for (int32 Index = 0; Index < AttributeIdOffsetStrides.Num(); ++Index)
		{
			Parameters.AttributeIdOffsetStrides[Index] = AttributeIdOffsetStrides[Index];
		}

		Parameters.SequenceIndexAttributeId = SequenceIndexAttributeId;

		Parameters.PrimitiveIds = PrimitiveIdsBufferSRV;
		Parameters.PrimitiveStringKeys = PrimitiveStringKeysBufferSRV;
		Parameters.PrimitiveAnimationSequenceCounts = PrimitiveAnimationSequenceCountsBufferSRV;

		for (int32 Index = 0; Index < SelectionCDF.Num(); ++Index)
		{
			GET_SCALAR_ARRAY_ELEMENT(Parameters.SelectionCDF, Index) = SelectionCDF[Index];
		}

		Parameters.ApplyBounds = PrimitiveMeshBoundsMin.IsEmpty() ? 0 : 1;

		Parameters.PrimitiveMeshBoundsMin = PrimitiveMeshBoundsMinBufferSRV;
		Parameters.PrimitiveMeshBoundsMax = PrimitiveMeshBoundsMaxBufferSRV;
	}
}

#undef LOCTEXT_NAMESPACE
