// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGCopyPointsAnalysisDataInterface.h"

#include "PCGContext.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Elements/PCGCopyPoints.h"

#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCopyPointsAnalysisDataInterface)

void UPCGCopyPointsAnalysisDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CopyPoints_GetMatchAttributeId"))
		.AddReturnType(FShaderValueType::Get(EShaderFundamentalType::Int));

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("CopyPoints_GetSelectedFlagAttributeId"))
		.AddReturnType(FShaderValueType::Get(EShaderFundamentalType::Int));
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGCopyPointsAnalysisDataInterfaceParameters,)
	SHADER_PARAMETER(int32, MatchAttributeId)
	SHADER_PARAMETER(int32, SelectedFlagAttributeId)
END_SHADER_PARAMETER_STRUCT()

void UPCGCopyPointsAnalysisDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGCopyPointsAnalysisDataInterfaceParameters>(UID);
}

void UPCGCopyPointsAnalysisDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	OutHLSL += FString::Format(TEXT(
		"int {DataInterfaceName}_MatchAttributeId;\n"
		"int {DataInterfaceName}_SelectedFlagAttributeId;\n"
		"\n"
		"int CopyPoints_GetMatchAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_MatchAttributeId; }\n"
		"int CopyPoints_GetSelectedFlagAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_SelectedFlagAttributeId; }\n"
		), TemplateArgs);
}

UComputeDataProvider* UPCGCopyPointsAnalysisDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGCopyPointsAnalysisDataProvider>();
}

void UPCGCopyPointsAnalysisDataProvider::Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCopyPointsAnalysisDataProvider::Initialize);

	Super::Initialize(InDataInterface, InBinding, InInputMask, InOutputMask);

	const UPCGCopyPointsAnalysisDataInterface* DataInterface = CastChecked<UPCGCopyPointsAnalysisDataInterface>(InDataInterface);
	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);

	Settings = CastChecked<UPCGCopyPointsSettings>(DataInterface->ProducerKernel->GetSettings());

	// Resolve attribute IDs from incoming data.
	const FName MatchAttributeName = Settings->MatchAttribute;
	MatchAttributeId = Binding->GetAttributeId(MatchAttributeName, EPCGKernelAttributeType::Int);
	ensure(MatchAttributeId != INDEX_NONE);

	SelectedFlagAttributeId = Binding->GetAttributeId(PCGCopyPointsConstants::SelectedFlagAttributeName, EPCGKernelAttributeType::Bool);
	ensure(SelectedFlagAttributeId != INDEX_NONE);
}

FComputeDataProviderRenderProxy* UPCGCopyPointsAnalysisDataProvider::GetRenderProxy()
{
	const UPCGCopyPointsSettings* SettingsPtr = Settings;
	check(SettingsPtr);

	FPCGCopyPointsAnalysisDataProviderProxy::FCopyPointsAnalysisData_RenderThread ProxyData;
	ProxyData.MatchAttributeId = MatchAttributeId;
	ProxyData.SelectedFlagAttributeId = SelectedFlagAttributeId;

	return new FPCGCopyPointsAnalysisDataProviderProxy(MoveTemp(ProxyData));
}

bool FPCGCopyPointsAnalysisDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGCopyPointsAnalysisDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);
	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];
		Parameters.MatchAttributeId = Data.MatchAttributeId;
		Parameters.SelectedFlagAttributeId = Data.SelectedFlagAttributeId;
	}
}
