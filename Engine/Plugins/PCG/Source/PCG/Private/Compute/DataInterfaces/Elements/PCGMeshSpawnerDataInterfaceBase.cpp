// Copyright Epic Games, Inc. All Rights Reserved.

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
		.SetName(TEXT("SMSpawner_GetSelectorAttributeId"))
		.AddReturnType(EShaderFundamentalType::Uint); // Attribute id to get mesh path string key from, or invalid if we should use CDF instead.

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetNumAttributes"))
		.AddReturnType(EShaderFundamentalType::Uint); // Num attributes

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetNumPrimitives"))
		.AddReturnType(EShaderFundamentalType::Uint); // Num primitives

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_ShouldApplyBounds"))
		.AddReturnType(EShaderFundamentalType::Bool);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetPrimitiveMeshBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3) // Local bounds min
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetPrimitiveMeshBoundsMax"))
		.AddReturnType(EShaderFundamentalType::Float, 3) // Local bounds max
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetAttributeIdOffsetStride"))
		.AddReturnType(EShaderFundamentalType::Uint, 4)
		.AddParam(EShaderFundamentalType::Uint); // InAttributeIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetPrimitiveStringKey"))
		.AddReturnType(EShaderFundamentalType::Int) // String key
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetPrimitiveIndexFromPrimitiveId"))
		.AddReturnType(EShaderFundamentalType::Uint) // Primitive index
		.AddParam(EShaderFundamentalType::Int); // InPrimitiveId

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetPrimitiveSelectionCDF"))
		.AddReturnType(EShaderFundamentalType::Float) // CDF value
		.AddParam(EShaderFundamentalType::Uint); // InPrimitiveIndex

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetSelectedMeshAttributeId"))
		.AddReturnType(EShaderFundamentalType::Uint); // Attribute id to output mesh path string key to

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetNumCullingCells"))
		.AddReturnType(EShaderFundamentalType::Int, 3); // Number of culling cells that the primitive volume overlaps, per dimension

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetNumCullingCellsTotal"))
		.AddReturnType(EShaderFundamentalType::Int); // Total number of culling cells that the primitive volume overlaps

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SMSpawner_GetBucketExtent"))
		.AddReturnType(EShaderFundamentalType::Float);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMeshSpawnerDataInterfaceParameters,)
	SHADER_PARAMETER_ARRAY(FUintVector4, AttributeIdOffsetStrides, [UPCGMeshSpawnerDataInterfaceBase::MAX_ATTRIBUTES])
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int32>, PrimitiveIds)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int32>, PrimitiveStringKeys)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector4f>, PrimitiveMeshBoundsMin)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector4f>, PrimitiveMeshBoundsMax)
	SHADER_PARAMETER_SCALAR_ARRAY(float, SelectionCDF, [PCGComputeConstants::MAX_PRIMITIVE_COMPONENTS_PER_SPAWNER])
	SHADER_PARAMETER(uint32, NumAttributes)
	SHADER_PARAMETER(uint32, NumPrimitives)
	SHADER_PARAMETER(int32, SelectorAttributeId)
	SHADER_PARAMETER(int32, SelectedMeshAttributeId)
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
		"DECLARE_SCALAR_ARRAY(float, {DataInterfaceName}_SelectionCDF, {MaxPrimitives});\n"
		"\n"
		"int SMSpawner_GetSelectorAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_SelectorAttributeId;\n"
		"}\n"
		"\n"
		"uint SMSpawner_GetNumAttributes_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumAttributes;\n"
		"}\n"
		"\n"
		"uint4 SMSpawner_GetAttributeIdOffsetStride_{DataInterfaceName}(uint InAttributeIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_AttributeIdOffsetStrides[InAttributeIndex];\n"
		"}\n"
		"\n"
		"uint SMSpawner_GetNumPrimitives_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumPrimitives;\n"
		"}\n"
		"\n"
		"bool SMSpawner_ShouldApplyBounds_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_ApplyBounds > 0;\n"
		"}\n"
		"\n"
		"float3 SMSpawner_GetPrimitiveMeshBoundsMin_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveMeshBoundsMin[InPrimitiveIndex].xyz;\n"
		"}\n"
		"\n"
		"float3 SMSpawner_GetPrimitiveMeshBoundsMax_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveMeshBoundsMax[InPrimitiveIndex].xyz;\n"
		"}\n"
		"\n"
		"int SMSpawner_GetPrimitiveStringKey_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return {DataInterfaceName}_PrimitiveStringKeys[InPrimitiveIndex];\n"
		"}\n"
		"\n"
		"uint SMSpawner_GetPrimitiveIndexFromPrimitiveId_{DataInterfaceName}(int InPrimitiveId)\n"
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
		"float SMSpawner_GetPrimitiveSelectionCDF_{DataInterfaceName}(uint InPrimitiveIndex)\n"
		"{\n"
		"	return GET_SCALAR_ARRAY_ELEMENT({DataInterfaceName}_SelectionCDF, InPrimitiveIndex);\n"
		"}\n"
		"\n"
		"int SMSpawner_GetSelectedMeshAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_SelectedMeshAttributeId;\n"
		"}\n"
		"\n"
		"int3 SMSpawner_GetNumCullingCells_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumCullingCells;\n"
		"}\n"
		"\n"
		"int SMSpawner_GetNumCullingCellsTotal_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumCullingCellsTotal;\n"
		"}\n"
		"\n"
		"float3 SMSpawner_GetBoundsMin_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BoundsMin;\n"
		"}\n"
		"\n"
		"float SMSpawner_GetBucketExtent_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BucketExtent;\n"
		"}\n"
	), TemplateArgs);
}

FComputeDataProviderRenderProxy* UPCGMeshSpawnerDataProviderBase::GetRenderProxy()
{
	return new FPCGMeshSpawnerDataProviderProxy(
		AttributeIdOffsetStrides, SelectorAttributeId, PrimitiveIds, PrimitiveStringKeys, PrimitiveSelectionCDF, SelectedMeshAttributeId, PrimitiveMeshBounds, NumCullingCells, NumCullingCellsTotal, BoundsMin, CullingCellExtent);
}

void UPCGMeshSpawnerDataProviderBase::Reset()
{
	Super::Reset();

	AttributeIdOffsetStrides.Empty();
	PrimitiveIds.Empty();
	PrimitiveStringKeys.Empty();
	PrimitiveMeshBounds.Empty();
	PrimitiveSelectionCDF.Empty();
	SelectorAttributeId = INDEX_NONE;
	SelectedMeshAttributeId = INDEX_NONE;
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

void UPCGMeshSpawnerDataProviderBase::ResolveSelectorAttributeId(FPCGContext* InContext, UPCGDataBinding* InBinding, FName InSelectorName, bool bAllowIntegerSelector)
{
	const TSharedPtr<const FPCGDataCollectionDesc> InputDataDesc = InBinding->GetCachedKernelPinDataDesc(GetProducerKernel(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

	if (!ensure(InputDataDesc))
	{
		return;
	}

	bool bAnyPointsPresent = false;

	for (const FPCGDataDesc& Desc : InputDataDesc->GetDataDescriptions())
	{
		if (Desc.GetElementCount().X <= 0)
		{
			continue;
		}

		bAnyPointsPresent = true;

		for (const FPCGKernelAttributeDesc& AttributeDesc : Desc.GetAttributeDescriptions())
		{
			if (AttributeDesc.GetAttributeKey().GetIdentifier().Name == InSelectorName
				&& (AttributeDesc.GetAttributeKey().GetType() == EPCGKernelAttributeType::StringKey || (bAllowIntegerSelector && AttributeDesc.GetAttributeKey().GetType() == EPCGKernelAttributeType::Int)))
			{
				SelectorAttributeId = AttributeDesc.GetAttributeId();
				break;
			}
		}

		if (SelectorAttributeId != INDEX_NONE)
		{
			break;
		}
	}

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

FPCGMeshSpawnerDataProviderProxy::FPCGMeshSpawnerDataProviderProxy(
	const TArray<FUintVector4>& InAttributeIdOffsetStrides,
	int32 InSelectorAttributeId,
	const TArray<int32>& InPrimitiveIds,
	const TArray<int32>& InPrimitiveStringKeys,
	TArray<float> InSelectionCDF,
	int32 InSelectedMeshAttributeId,
	const TArray<FBox>& InPrimitiveMeshBounds,
	FIntVector InNumSubdivisions,
	int32 InNumSubdivisionsTotal,
	FVector3f InBoundsMin,
	float InBucketExtent)
	: AttributeIdOffsetStrides(InAttributeIdOffsetStrides)
	, SelectionCDF(InSelectionCDF)
	, SelectorAttributeId(InSelectorAttributeId)
	, PrimitiveIds(InPrimitiveIds)
	, PrimitiveStringKeys(InPrimitiveStringKeys)
	, SelectedMeshAttributeId(InSelectedMeshAttributeId)
	, NumCullingCells(InNumSubdivisions)
	, NumCullingCellsTotal(InNumSubdivisionsTotal)
	, CullingCellExtent(InBucketExtent)
	, BoundsMin(InBoundsMin)
{
	PrimitiveMeshBoundsMin.Reserve(InPrimitiveMeshBounds.Num());
	PrimitiveMeshBoundsMax.Reserve(InPrimitiveMeshBounds.Num());

	for (int Index = 0; Index < InPrimitiveMeshBounds.Num(); ++Index)
	{
		PrimitiveMeshBoundsMin.Add(FVector4f(InPrimitiveMeshBounds[Index].Min.X, InPrimitiveMeshBounds[Index].Min.Y, InPrimitiveMeshBounds[Index].Min.Z, /*Unused*/0.0f));
		PrimitiveMeshBoundsMax.Add(FVector4f(InPrimitiveMeshBounds[Index].Max.X, InPrimitiveMeshBounds[Index].Max.Y, InPrimitiveMeshBounds[Index].Max.Z, /*Unused*/0.0f));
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

		Parameters.PrimitiveIds = PrimitiveIdsBufferSRV;
		Parameters.PrimitiveStringKeys = PrimitiveStringKeysBufferSRV;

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
