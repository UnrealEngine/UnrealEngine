// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTransformPointsDataInterface.h"

#include "PCGContext.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGKernelParamsCache.h"
#include "Elements/PCGTransformPoints.h"
#include "Compute/Elements/PCGTransformPointsKernel.h"

#include "GlobalRenderResources.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "Algo/Find.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTransformPointsDataInterface)

#define LOCTEXT_NAMESPACE "PCGTransformPointsDataInterface"

void UPCGTransformPointsDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	// Overridable params are registered by the base class.
	Super::GetSupportedInputs(OutFunctions);

	// Non-overridable params.
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("TransformPoints_GetApplyToAttribute"))
		.AddReturnType(FShaderValueType::Get(EShaderFundamentalType::Uint, 1));

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("TransformPoints_GetAttributeId"))
		.AddReturnType(FShaderValueType::Get(EShaderFundamentalType::Int, 1));
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGTransformPointsDataInterfaceParameters,)
	SHADER_PARAMETER(FVector3f, OffsetMin)
	SHADER_PARAMETER(FVector3f, OffsetMax)
	SHADER_PARAMETER(uint32, bAbsoluteOffset)
	SHADER_PARAMETER(FVector3f, RotationMin)
	SHADER_PARAMETER(FVector3f, RotationMax)
	SHADER_PARAMETER(uint32, bAbsoluteRotation)
	SHADER_PARAMETER(FVector3f, ScaleMin)
	SHADER_PARAMETER(FVector3f, ScaleMax)
	SHADER_PARAMETER(uint32, bAbsoluteScale)
	SHADER_PARAMETER(uint32, bUniformScale)
	SHADER_PARAMETER(uint32, bRecomputeSeed)
	SHADER_PARAMETER(uint32, bApplyToAttribute)
	SHADER_PARAMETER(int32, AttributeId)
END_SHADER_PARAMETER_STRUCT()

void UPCGTransformPointsDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGTransformPointsDataInterfaceParameters>(UID);
}

void UPCGTransformPointsDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	// Overridable params are handled by the base class.
	Super::GetHLSL(OutHLSL, InDataInterfaceName);

	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	// Non-overridable params only.
	OutHLSL += FString::Format(TEXT(
		"uint {DataInterfaceName}_bApplyToAttribute;\n"
		"int {DataInterfaceName}_AttributeId;\n"
		"\n"
		"uint TransformPoints_GetApplyToAttribute_{DataInterfaceName}() { return {DataInterfaceName}_bApplyToAttribute; }\n"
		"int TransformPoints_GetAttributeId_{DataInterfaceName}() { return {DataInterfaceName}_AttributeId; }\n"
		), TemplateArgs);
}

UComputeDataProvider* UPCGTransformPointsDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGTransformPointsDataProvider>();
}

bool UPCGTransformPointsDataProvider::PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding)
{
	check(InBinding);

	if (!Super::PerformPreExecuteReadbacks_GameThread(InBinding))
	{
		return false;
	}

	KernelParams = InBinding->GetCachedKernelParams(GetProducerKernel());

	return true;
}

FComputeDataProviderRenderProxy* UPCGTransformPointsDataProvider::GetRenderProxy()
{
	const UPCGTransformPointsSettings* Settings = CastChecked<UPCGTransformPointsSettings>(GetProducerKernel()->GetSettings());

	FPCGTransformPointsDataProviderProxy::FData ProxyData;

	// GPU-overridable params read from KernelParams (supports overrides via connected pins).
	if (ensure(KernelParams))
	{
		ProxyData.OffsetMin = KernelParams->GetValueVector(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, OffsetMin));
		ProxyData.OffsetMax = KernelParams->GetValueVector(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, OffsetMax));
		ProxyData.bAbsoluteOffset = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, bAbsoluteOffset));
		// Store as raw FRotator components (Pitch, Yaw, Roll) to match the attribute buffer layout
		// used by the overridable system. The shader expects this ordering (not Euler).
		const FRotator RotMin = KernelParams->GetValueRotator(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, RotationMin));
		const FRotator RotMax = KernelParams->GetValueRotator(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, RotationMax));
		ProxyData.RotationMin = FVector(RotMin.Pitch, RotMin.Yaw, RotMin.Roll);
		ProxyData.RotationMax = FVector(RotMax.Pitch, RotMax.Yaw, RotMax.Roll);
		ProxyData.bAbsoluteRotation = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, bAbsoluteRotation));
		ProxyData.ScaleMin = KernelParams->GetValueVector(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, ScaleMin));
		ProxyData.ScaleMax = KernelParams->GetValueVector(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, ScaleMax));
		ProxyData.bAbsoluteScale = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, bAbsoluteScale));
		ProxyData.bUniformScale = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, bUniformScale));
		ProxyData.bRecomputeSeed = KernelParams->GetValueBool(GET_MEMBER_NAME_CHECKED(UPCGTransformPointsSettings, bRecomputeSeed));
	}

	// Non-overridable params read directly from Settings.
	ProxyData.bApplyToAttribute = Settings->bApplyToAttribute;
	ProxyData.AttributeId = AttributeId;

	return new FPCGTransformPointsDataProviderProxy(MoveTemp(ProxyData));
}

void UPCGTransformPointsDataProvider::Reset()
{
	Super::Reset();

	KernelParams = nullptr;
	AttributeId = INDEX_NONE;
}

bool UPCGTransformPointsDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
	FPCGContext* Context = ContextHandle ? ContextHandle->GetContext() : nullptr;
	if (!ensure(Context))
	{
		return true;
	}

	const UPCGTransformPointsSettings* Settings = CastChecked<UPCGTransformPointsSettings>(GetProducerKernel()->GetSettings());

	if (Settings->bApplyToAttribute && AttributeId == INDEX_NONE)
	{
		const TSharedPtr<const FPCGDataCollectionDesc> InputDataDesc = InBinding->GetCachedKernelPinDataDesc(GetProducerKernel(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);

		if (!ensure(InputDataDesc))
		{
			return true;
		}

		bool bAnyPointsPresent = false;

		for (const FPCGDataDesc& Desc : InputDataDesc->GetDataDescriptions())
		{
			if (Desc.GetElementCount().X <= 0)
			{
				continue;
			}

			bAnyPointsPresent = true;
			
			const FPCGKernelAttributeDesc* It = Algo::FindByPredicate(Desc.GetAttributeDescriptions(), [Settings](const FPCGKernelAttributeDesc& AttributeDesc)
			{
				return AttributeDesc.GetAttributeKey().GetIdentifier().Name == Settings->AttributeName && AttributeDesc.GetAttributeKey().GetType() == EPCGKernelAttributeType::Transform;
			});
			
			if (It)
			{
				AttributeId = It->GetAttributeId();
				break;
			}
		}

		// Mute this error if the point data is empty.
		if (AttributeId == INDEX_NONE && !InputDataDesc->GetDataDescriptions().IsEmpty() && bAnyPointsPresent)
		{
			PCG_KERNEL_VALIDATION_ERR(Context, Settings, FText::Format(
				LOCTEXT("TransformPointsAttributeNotFound", "Transform points attribute '{0}' not found."),
				FText::FromName(Settings->AttributeName)));
		}
	}

	return true;
}

bool FPCGTransformPointsDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGTransformPointsDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);

	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];
		Parameters.OffsetMin = static_cast<FVector3f>(Data.OffsetMin);
		Parameters.OffsetMax = static_cast<FVector3f>(Data.OffsetMax);
		Parameters.bAbsoluteOffset = Data.bAbsoluteOffset;
		Parameters.RotationMin = static_cast<FVector3f>(Data.RotationMin);
		Parameters.RotationMax = static_cast<FVector3f>(Data.RotationMax);
		Parameters.bAbsoluteRotation = Data.bAbsoluteRotation;
		Parameters.ScaleMin = static_cast<FVector3f>(Data.ScaleMin);
		Parameters.ScaleMax = static_cast<FVector3f>(Data.ScaleMax);
		Parameters.bAbsoluteScale = Data.bAbsoluteScale;
		Parameters.bUniformScale = Data.bUniformScale;
		Parameters.bRecomputeSeed = Data.bRecomputeSeed;
		Parameters.bApplyToAttribute = Data.bApplyToAttribute;
		Parameters.AttributeId = Data.AttributeId;
	}
}

#undef LOCTEXT_NAMESPACE
