// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGCountUniqueAttributeValuesDataInterface.h"

#include "PCGGraphExecutionStateInterface.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/BuiltInKernels/PCGCountUniqueAttributeValuesKernel.h"
#include "Elements/Metadata/PCGMetadataPartition.h"
#include "Elements/Metadata/PCGMetadataPartitionKernel.h"

#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCountUniqueAttributeValuesDataInterface)

void UPCGCountUniqueAttributeValuesDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetAttributeToCountId"))
		.AddReturnType(EShaderFundamentalType::Int);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetOutputCountAttributeId"))
		.AddReturnType(EShaderFundamentalType::Int);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetOutputValueAttributeId"))
		.AddReturnType(EShaderFundamentalType::Int);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetEmitPerDataCounts"))
		.AddReturnType(EShaderFundamentalType::Bool);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetBucketExtent"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetNumBuckets"))
		.AddReturnType(EShaderFundamentalType::Int, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetNumBucketsTotal"))
		.AddReturnType(EShaderFundamentalType::Int);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGCountUniqueAttributeValuesDataInterfaceParameters,)
	SHADER_PARAMETER(int32, AttributeToCountId)
	SHADER_PARAMETER(int32, OutputValueAttributeId)
	SHADER_PARAMETER(int32, OutputCountAttributeId)
	SHADER_PARAMETER(uint32, EmitPerDataCounts)
	SHADER_PARAMETER(FVector3f, BoundsMin)
	SHADER_PARAMETER(float, BucketExtent)
	SHADER_PARAMETER(FIntVector, NumBuckets)
END_SHADER_PARAMETER_STRUCT()

void UPCGCountUniqueAttributeValuesDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGCountUniqueAttributeValuesDataInterfaceParameters>(UID);
}

void UPCGCountUniqueAttributeValuesDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	OutHLSL += FString::Format(TEXT(
		"int {DataInterfaceName}_AttributeToCountId;\n"
		"int {DataInterfaceName}_OutputValueAttributeId;\n"
		"int {DataInterfaceName}_OutputCountAttributeId;\n"
		"uint {DataInterfaceName}_EmitPerDataCounts;\n"
		"float3 {DataInterfaceName}_BoundsMin;\n"
		"float {DataInterfaceName}_BucketExtent;\n"
		"int3 {DataInterfaceName}_NumBuckets;\n"
		"\n"
		"int CountUniqueValues_GetAttributeToCountId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_AttributeToCountId;\n"
		"}\n"
		"\n"
		"int CountUniqueValues_GetOutputValueAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_OutputValueAttributeId;\n"
		"}\n"
		"\n"
		"int CountUniqueValues_GetOutputCountAttributeId_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_OutputCountAttributeId;\n"
		"}\n"
		"\n"
		"bool CountUniqueValues_GetEmitPerDataCounts_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_EmitPerDataCounts > 0;\n"
		"}\n"
		"\n"
		"float3 CountUniqueValues_GetBoundsMin_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BoundsMin;\n"
		"}\n"
		"\n"
		"float CountUniqueValues_GetBucketExtent_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_BucketExtent;\n"
		"}\n"
		"\n"
		"int3 CountUniqueValues_GetNumBuckets_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumBuckets;\n"
		"}\n"
		"\n"
		"int CountUniqueValues_GetNumBucketsTotal_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_NumBuckets.x * {DataInterfaceName}_NumBuckets.y * {DataInterfaceName}_NumBuckets.z;\n"
		"}\n"
	), TemplateArgs);
}

UComputeDataProvider* UPCGCountUniqueAttributeValuesDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGCountUniqueAttributeValuesDataProvider>();
}

void UPCGCountUniqueAttributeValuesDataProvider::Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCountUniqueAttributeValuesDataProvider::Initialize);

	Super::Initialize(InDataInterface, InBinding, InInputMask, InOutputMask);

	const UPCGCountUniqueAttributeValuesDataInterface* DataInterface = CastChecked<UPCGCountUniqueAttributeValuesDataInterface>(InDataInterface);

	AttributeToCountName = DataInterface->GetAttributeToCountName();
	bEmitPerDataCounts = DataInterface->GetEmitPerDataCounts();
	bOutputRawBuffer = DataInterface->GetOutputRawBuffer();

	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);
	BoundsMin = FVector3f(Binding->GetExecutionSource()->GetExecutionState().GetBounds().Min);

	NumBuckets = Binding->GetMaxNumCullingCells(DataInterface->GetBucketingCellExtent());
	BucketExtent = static_cast<double>(DataInterface->GetBucketingCellExtent());
}

bool UPCGCountUniqueAttributeValuesDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCountUniqueAttributeValuesDataInterface::PrepareForExecute_GameThread);
	check(InBinding);

	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	if (!bOutputRawBuffer)
	{
		OutputValueAttributeId = InBinding->GetAttributeId(PCGCountUniqueAttributeValuesConstants::ValueAttributeName, EPCGKernelAttributeType::Int);
		check(OutputValueAttributeId != -1);
		OutputCountAttributeId = InBinding->GetAttributeId(PCGCountUniqueAttributeValuesConstants::ValueCountAttributeName, EPCGKernelAttributeType::Int);
		check(OutputCountAttributeId != -1);
	}

	AttributeToCountId = InBinding->GetAttributeId(AttributeToCountName, EPCGKernelAttributeType::StringKey);
	if (AttributeToCountId == INDEX_NONE)
	{
		AttributeToCountId = InBinding->GetAttributeId(AttributeToCountName, EPCGKernelAttributeType::Int);
	}

	return true;
}

FComputeDataProviderRenderProxy* UPCGCountUniqueAttributeValuesDataProvider::GetRenderProxy()
{
	FPCGCountUniqueAttributeValuesProviderProxy::FCountUniqueValuesData_RenderThread Data =
	{
		.AttributeToCountId = AttributeToCountId,
		.OutputValueAttributeId = OutputValueAttributeId,
		.OutputCountAttributeId = OutputCountAttributeId,
		.bEmitPerDataCounts = bEmitPerDataCounts,
		.BoundsMin = BoundsMin,
		.BucketExtent = static_cast<float>(BucketExtent),
		.NumBuckets = NumBuckets,
	};

	return new FPCGCountUniqueAttributeValuesProviderProxy(MoveTemp(Data));
}

void UPCGCountUniqueAttributeValuesDataProvider::Reset()
{
	AttributeToCountName = NAME_None;
	AttributeToCountId = INDEX_NONE;
	OutputValueAttributeId = INDEX_NONE;
	OutputCountAttributeId = INDEX_NONE;
	bEmitPerDataCounts = true;
	bOutputRawBuffer = false;
	BoundsMin = FVector3f::ZeroVector;
	NumBuckets = FIntVector();
	BucketExtent = 0.0;

	Super::Reset();
}

bool FPCGCountUniqueAttributeValuesProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return (InValidationData.ParameterStructSize == sizeof(FParameters));
}

void FPCGCountUniqueAttributeValuesProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];

		Parameters.AttributeToCountId = Data.AttributeToCountId;
		Parameters.OutputValueAttributeId = Data.OutputValueAttributeId;
		Parameters.OutputCountAttributeId = Data.OutputCountAttributeId;
		Parameters.EmitPerDataCounts = Data.bEmitPerDataCounts ? 1u : 0u;
		Parameters.BoundsMin = Data.BoundsMin;
		Parameters.BucketExtent = Data.BucketExtent;
		Parameters.NumBuckets = Data.NumBuckets;
	}
}
