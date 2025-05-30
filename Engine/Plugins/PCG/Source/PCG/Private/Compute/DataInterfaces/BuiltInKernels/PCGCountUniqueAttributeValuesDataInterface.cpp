// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGCountUniqueAttributeValuesDataInterface.h"

#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGDataBinding.h"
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
		.SetName(TEXT("CountUniqueValues_GetValueIndex"))
		.AddReturnType(EShaderFundamentalType::Uint)
		.AddParam(EShaderFundamentalType::Uint) // InOutputDataIndex
		.AddParam(EShaderFundamentalType::Uint); // InAttributeValue

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CountUniqueValues_GetEmitPerDataCounts"))
		.AddReturnType(EShaderFundamentalType::Bool);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGCountUniqueAttributeValuesDataInterfaceParameters,)
	SHADER_PARAMETER(int32, AttributeToCountId)
	SHADER_PARAMETER(int32, OutputValueAttributeId)
	SHADER_PARAMETER(int32, OutputCountAttributeId)
	SHADER_PARAMETER(uint32, EmitPerDataCounts)
	SHADER_PARAMETER(int32, MaxAttributeValueAcrossAllData)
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
		"int {DataInterfaceName}_MaxAttributeValueAcrossAllData;\n"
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
		"uint CountUniqueValues_GetValueIndex_{DataInterfaceName}(uint InOutputDataIndex, int InAttributeValue)\n"
		"{\n"
		"	return (uint)( (int)InOutputDataIndex * {DataInterfaceName}_MaxAttributeValueAcrossAllData + InAttributeValue );\n"
		"}\n"
		"\n"
		"bool CountUniqueValues_GetEmitPerDataCounts_{DataInterfaceName}()\n"
		"{\n"
		"	return {DataInterfaceName}_EmitPerDataCounts > 0;\n"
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
	Kernel = DataInterface->ProducerKernel;

	AttributeToCountName = DataInterface->AttributeToCountName;
	bEmitPerDataCounts = DataInterface->bEmitPerDataCounts;
}

bool UPCGCountUniqueAttributeValuesDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCountUniqueAttributeValuesDataInterface::PrepareForExecute_GameThread);
	check(InBinding);

	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	OutputValueAttributeId = InBinding->GetAttributeId(PCGCountUniqueAttributeValuesConstants::ValueAttributeName, EPCGKernelAttributeType::Int);
	check(OutputValueAttributeId != -1);
	OutputCountAttributeId = InBinding->GetAttributeId(PCGCountUniqueAttributeValuesConstants::ValueCountAttributeName, EPCGKernelAttributeType::Int);
	check(OutputCountAttributeId != -1);

	const FPCGDataCollectionDesc* InputDataDesc = InBinding->GetCachedKernelPinDataDesc(Kernel, PCGPinConstants::DefaultInputLabel, /*bIsInput*/true);

	if (!ensure(InputDataDesc))
	{
		return true;
	}

	AttributeToCountId = InBinding->GetAttributeId(AttributeToCountName, EPCGKernelAttributeType::StringKey);

	TArray<TArray<int32>> UniqueStringKeyValuesPerOutputData;

	if (AttributeToCountId != INDEX_NONE)
	{
		if (bEmitPerDataCounts)
		{
			// Gather unique string key values for each data.
			for (int InputIndex = 0; InputIndex < InputDataDesc->DataDescs.Num(); ++InputIndex)
			{
				const FPCGDataDesc& DataDesc = InputDataDesc->DataDescs[InputIndex];

				TArray<int32> UniqueStringKeyValues;

				for (const FPCGKernelAttributeDesc& AttributeDesc : DataDesc.AttributeDescs)
				{
					if (AttributeDesc.AttributeId == AttributeToCountId)
					{
						UniqueStringKeyValues = AttributeDesc.GetUniqueStringKeys();
						break;
					}
				}

				UniqueStringKeyValuesPerOutputData.Emplace_GetRef() = MoveTemp(UniqueStringKeyValues);
			}
		}
		else
		{
			// Gather unique string key values across all data.
			InputDataDesc->GetUniqueStringKeyValues(AttributeToCountId, UniqueStringKeyValuesPerOutputData.Emplace_GetRef());
		}
	}

	MaxAttributeValueAcrossAllData = INDEX_NONE;

	for (const TArray<int32>& UniqueStringKeyValues : UniqueStringKeyValuesPerOutputData)
	{
		for (int32 Value : UniqueStringKeyValues)
		{
			MaxAttributeValueAcrossAllData = FMath::Max(MaxAttributeValueAcrossAllData, Value);
		}
	}

	return true;
}

FComputeDataProviderRenderProxy* UPCGCountUniqueAttributeValuesDataProvider::GetRenderProxy()
{
	FPCGCountUniqueAttributeValuesProviderProxy::FCountUniqueValuesData_RenderThread Data;
	Data.AttributeToCountId = AttributeToCountId;
	Data.MaxAttributeValueAcrossAllData = MaxAttributeValueAcrossAllData;
	Data.OutputValueAttributeId = OutputValueAttributeId;
	Data.OutputCountAttributeId = OutputCountAttributeId;
	Data.bEmitPerDataCounts = bEmitPerDataCounts;

	return new FPCGCountUniqueAttributeValuesProviderProxy(MoveTemp(Data));
}

void UPCGCountUniqueAttributeValuesDataProvider::Reset()
{
	Kernel = nullptr;
	AttributeToCountName = NAME_None;
	AttributeToCountId = INDEX_NONE;
	OutputValueAttributeId = INDEX_NONE;
	OutputCountAttributeId = INDEX_NONE;
	bEmitPerDataCounts = true;
	MaxAttributeValueAcrossAllData = INDEX_NONE;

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
		Parameters.MaxAttributeValueAcrossAllData = Data.MaxAttributeValueAcrossAllData + 1;
	}
}
