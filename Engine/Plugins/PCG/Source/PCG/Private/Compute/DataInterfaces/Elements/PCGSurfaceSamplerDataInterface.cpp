// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGSurfaceSamplerDataInterface.h"

#include "Compute/PCGDataBinding.h"
#include "Compute/Elements/PCGSurfaceSamplerKernel.h"
#include "Data/PCGLandscapeData.h"
#include "Elements/PCGSurfaceSampler.h"

#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"

#include <cmath>
#include <limits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSurfaceSamplerDataInterface)

void UPCGSurfaceSamplerDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetCellMin"))
		.AddReturnType(EShaderFundamentalType::Int, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetCellCountX"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetGridOrigin"))
		.AddReturnType(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetCellSize"))
		.AddReturnType(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetInnerCellOffset"))
		.AddReturnType(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetInnerCellSize"))
		.AddReturnType(EShaderFundamentalType::Float, 2);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetPreProjectionDisplacement"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetPreProjectionOrigin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetPreProjectionRotation"))
		.AddReturnType(EShaderFundamentalType::Float, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetRatio"))
		.AddReturnType(EShaderFundamentalType::Float);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetPointExtents"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetWorldToLocal"))
		.AddReturnType(EShaderFundamentalType::Float, 4, 4);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetLocalBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetLocalBoundsMax"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetBoundsMin"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetBoundsMax"))
		.AddReturnType(EShaderFundamentalType::Float, 3);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetBoxCheckEnabled"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetKeepZeroDensityPoints"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetBoundsCheckEnabled"))
		.AddReturnType(EShaderFundamentalType::Uint);

	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("SurfaceSampler_GetNeedsLocalTransformation"))
		.AddReturnType(EShaderFundamentalType::Uint);
}

BEGIN_SHADER_PARAMETER_STRUCT(FPCGSurfaceSamplerDataInterfaceParameters,)
	SHADER_PARAMETER(FMatrix44f, WorldToLocal)
	SHADER_PARAMETER(FVector3f, LocalBoundsMin)
	SHADER_PARAMETER(FVector3f, LocalBoundsMax)
	SHADER_PARAMETER(FVector4f, PreProjectionRotation)
	SHADER_PARAMETER(FVector3f, PreProjectionOrigin)
	SHADER_PARAMETER(FVector3f, PointExtents)
	SHADER_PARAMETER(FVector3f, BoundsMin)
	SHADER_PARAMETER(FVector3f, BoundsMax)
	SHADER_PARAMETER(FVector2f, GridOrigin)
	SHADER_PARAMETER(FVector2f, CellSize)
	SHADER_PARAMETER(FVector2f, InnerCellOffset)
	SHADER_PARAMETER(FVector2f, InnerCellSize)
	SHADER_PARAMETER(FIntPoint, CellMin)
	SHADER_PARAMETER(uint32, CellCountX)
	SHADER_PARAMETER(float, PreProjectionDisplacement)
	SHADER_PARAMETER(float, Ratio)
	SHADER_PARAMETER(uint32, BoxCheckEnabled)
	SHADER_PARAMETER(uint32, KeepZeroDensityPoints)
	SHADER_PARAMETER(uint32, BoundsCheckEnabled)
	SHADER_PARAMETER(uint32, NeedsLocalTransformation)
END_SHADER_PARAMETER_STRUCT()

void UPCGSurfaceSamplerDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGSurfaceSamplerDataInterfaceParameters>(UID);
}

void UPCGSurfaceSamplerDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{ TEXT("DataInterfaceName"), InDataInterfaceName },
	};

	OutHLSL += FString::Format(TEXT(
		"float4x4 {DataInterfaceName}_WorldToLocal;\n"
		"float3 {DataInterfaceName}_LocalBoundsMin;\n"
		"float3 {DataInterfaceName}_LocalBoundsMax;\n"
		"float4 {DataInterfaceName}_PreProjectionRotation;\n"
		"float3 {DataInterfaceName}_PreProjectionOrigin;\n"
		"float3 {DataInterfaceName}_PointExtents;\n"
		"float3 {DataInterfaceName}_BoundsMin;\n"
		"float3 {DataInterfaceName}_BoundsMax;\n"
		"float2 {DataInterfaceName}_GridOrigin;\n"
		"float2 {DataInterfaceName}_CellSize;\n"
		"float2 {DataInterfaceName}_InnerCellOffset;\n"
		"float2 {DataInterfaceName}_InnerCellSize;\n"
		"int2 {DataInterfaceName}_CellMin;\n"
		"uint {DataInterfaceName}_CellCountX;\n"
		"float {DataInterfaceName}_PreProjectionDisplacement;\n"
		"float {DataInterfaceName}_Ratio;\n"
		"uint {DataInterfaceName}_BoxCheckEnabled;\n"
		"uint {DataInterfaceName}_KeepZeroDensityPoints;\n"
		"uint {DataInterfaceName}_BoundsCheckEnabled;\n"
		"uint {DataInterfaceName}_NeedsLocalTransformation;\n"
		"\n"
		"int2 SurfaceSampler_GetCellMin_{DataInterfaceName}() { return {DataInterfaceName}_CellMin; }\n"
		"uint SurfaceSampler_GetCellCountX_{DataInterfaceName}() { return {DataInterfaceName}_CellCountX; }\n"
		"float2 SurfaceSampler_GetGridOrigin_{DataInterfaceName}() { return {DataInterfaceName}_GridOrigin; }\n"
		"float2 SurfaceSampler_GetCellSize_{DataInterfaceName}() { return {DataInterfaceName}_CellSize; }\n"
		"float2 SurfaceSampler_GetInnerCellOffset_{DataInterfaceName}() { return {DataInterfaceName}_InnerCellOffset; }\n"
		"float2 SurfaceSampler_GetInnerCellSize_{DataInterfaceName}() { return {DataInterfaceName}_InnerCellSize; }\n"
		"float SurfaceSampler_GetPreProjectionDisplacement_{DataInterfaceName}() { return {DataInterfaceName}_PreProjectionDisplacement; }\n"
		"float3 SurfaceSampler_GetPreProjectionOrigin_{DataInterfaceName}() { return {DataInterfaceName}_PreProjectionOrigin; }\n"
		"float4 SurfaceSampler_GetPreProjectionRotation_{DataInterfaceName}() { return {DataInterfaceName}_PreProjectionRotation; }\n"
		"float SurfaceSampler_GetRatio_{DataInterfaceName}() { return {DataInterfaceName}_Ratio; }\n"
		"float3 SurfaceSampler_GetPointExtents_{DataInterfaceName}() { return {DataInterfaceName}_PointExtents; }\n"
		"float4x4 SurfaceSampler_GetWorldToLocal_{DataInterfaceName}() { return {DataInterfaceName}_WorldToLocal; }\n"
		"float3 SurfaceSampler_GetLocalBoundsMin_{DataInterfaceName}() { return {DataInterfaceName}_LocalBoundsMin; }\n"
		"float3 SurfaceSampler_GetLocalBoundsMax_{DataInterfaceName}() { return {DataInterfaceName}_LocalBoundsMax; }\n"
		"float3 SurfaceSampler_GetBoundsMin_{DataInterfaceName}() { return {DataInterfaceName}_BoundsMin; }\n"
		"float3 SurfaceSampler_GetBoundsMax_{DataInterfaceName}() { return {DataInterfaceName}_BoundsMax; }\n"
		"uint SurfaceSampler_GetBoxCheckEnabled_{DataInterfaceName}() { return {DataInterfaceName}_BoxCheckEnabled; }\n"
		"uint SurfaceSampler_GetKeepZeroDensityPoints_{DataInterfaceName}() { return {DataInterfaceName}_KeepZeroDensityPoints; }\n"
		"uint SurfaceSampler_GetBoundsCheckEnabled_{DataInterfaceName}() { return {DataInterfaceName}_BoundsCheckEnabled; }\n"
		"uint SurfaceSampler_GetNeedsLocalTransformation_{DataInterfaceName}() { return {DataInterfaceName}_NeedsLocalTransformation; }\n"
		), TemplateArgs);
}

UComputeDataProvider* UPCGSurfaceSamplerDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGSurfaceSamplerDataProvider>();
}

bool UPCGSurfaceSamplerDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGSurfaceSamplerDataProvider::PrepareForExecute_GameThread);

	if (!Super::PrepareForExecute_GameThread(InBinding))
	{
		return false;
	}

	Data = PCGSurfaceSamplerDataInterface::FShaderData();

	const UPCGSurfaceSamplerKernel* Kernel = Cast<UPCGSurfaceSamplerKernel>(GetProducerKernel().Get());
	if (!ensure(Kernel) || !InBinding)
	{
		return true;
	}

	PCGSurfaceSampler::FSurfaceSamplerData SamplerData;
	UPCGSurfaceSamplerKernel::FBoundingShape BoundingShape;

	if (!Kernel->BuildSamplerData(InBinding, SamplerData, BoundingShape))
	{
		// Nothing to sample. The output data description will be empty, so the kernel will not dispatch any threads.
		return true;
	}

	Data.CellMin = FIntPoint(SamplerData.CellMinX, SamplerData.CellMinY);
	Data.CellCountX = static_cast<uint32>(1 + SamplerData.CellMaxX - SamplerData.CellMinX);
	Data.GridOrigin = FVector2f(
		static_cast<float>(SamplerData.CellMinX * SamplerData.CellSize.X),
		static_cast<float>(SamplerData.CellMinY * SamplerData.CellSize.Y));

	Data.CellSize = FVector2f(static_cast<float>(SamplerData.CellSize.X), static_cast<float>(SamplerData.CellSize.Y));
	Data.InnerCellOffset = FVector2f(static_cast<float>(SamplerData.InnerCellOffset.X), static_cast<float>(SamplerData.InnerCellOffset.Y));
	Data.InnerCellSize = FVector2f(static_cast<float>(SamplerData.InnerCellSize.X), static_cast<float>(SamplerData.InnerCellSize.Y));
	Data.PreProjectionDisplacement = static_cast<float>(SamplerData.PreProjectionDisplacement);
	Data.Ratio = SamplerData.Ratio;
	Data.PointExtents = FVector3f(SamplerData.Params.PointExtents);
	Data.NeedsLocalTransformation = SamplerData.bNeedsLocalTransformation ? 1u : 0u;

#if WITH_EDITORONLY_DATA
	Data.KeepZeroDensityPoints = SamplerData.Params.bKeepZeroDensityPoints ? 1u : 0u;
#endif

	if (BoundingShape.WorldClipBounds.IsValid)
	{
		// Round toward +infinity to preserve >= Min and < Max comparisons after converting bounds to float.
		const auto RoundUpToFloat = [](double Value)
		{
			float Result = static_cast<float>(Value);
			if (static_cast<double>(Result) < Value)
			{
				Result = std::nextafter(Result, std::numeric_limits<float>::infinity());
			}
			return Result;
		};

		Data.BoundsCheckEnabled = 1u;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Data.BoundsMin[Axis] = RoundUpToFloat(BoundingShape.WorldClipBounds.Min[Axis]);
			Data.BoundsMax[Axis] = RoundUpToFloat(BoundingShape.WorldClipBounds.Max[Axis]);
		}
	}

	if (BoundingShape.bCheckBoxContainment)
	{
		Data.BoxCheckEnabled = 1u;
		Data.WorldToLocal = FMatrix44f(BoundingShape.WorldToBox);
		Data.LocalBoundsMin = FVector3f(BoundingShape.BoxLocalBounds.Min);
		Data.LocalBoundsMax = FVector3f(BoundingShape.BoxLocalBounds.Max);
	}

	if (SamplerData.bNeedsLocalTransformation)
	{
		const TArray<int32> DataIndices = InBinding->GetPinInputDataIndices(Kernel, PCGSurfaceSamplerConstants::SurfaceLabel);
		const FPCGDataCollection& InputCollection = InBinding->GetInputDataCollection();
		if (DataIndices.Num() == 1 && InputCollection.TaggedData.IsValidIndex(DataIndices[0]))
		{
			if (const UPCGLandscapeData* SurfaceData = Cast<UPCGLandscapeData>(InputCollection.TaggedData[DataIndices[0]].Data))
			{
				const FTransform& SurfaceTransform = SurfaceData->GetTransform();
				const FQuat4f Rotation(FQuat::FindBetweenNormals(FVector::UpVector, SurfaceTransform.GetRotation().GetUpVector().GetSafeNormal()));

				Data.PreProjectionOrigin = FVector3f(SurfaceTransform.GetTranslation());
				Data.PreProjectionRotation = FVector4f(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
			}
		}
	}

	return true;
}

FComputeDataProviderRenderProxy* UPCGSurfaceSamplerDataProvider::GetRenderProxy()
{
	return new FPCGSurfaceSamplerDataProviderProxy(Data);
}

void UPCGSurfaceSamplerDataProvider::Reset()
{
	Data = PCGSurfaceSamplerDataInterface::FShaderData();

	Super::Reset();
}

bool FPCGSurfaceSamplerDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void FPCGSurfaceSamplerDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);

	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); ++InvocationIndex)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];
		Parameters.WorldToLocal = Data.WorldToLocal;
		Parameters.LocalBoundsMin = Data.LocalBoundsMin;
		Parameters.LocalBoundsMax = Data.LocalBoundsMax;
		Parameters.PreProjectionRotation = Data.PreProjectionRotation;
		Parameters.PreProjectionOrigin = Data.PreProjectionOrigin;
		Parameters.PointExtents = Data.PointExtents;
		Parameters.BoundsMin = Data.BoundsMin;
		Parameters.BoundsMax = Data.BoundsMax;
		Parameters.GridOrigin = Data.GridOrigin;
		Parameters.CellSize = Data.CellSize;
		Parameters.InnerCellOffset = Data.InnerCellOffset;
		Parameters.InnerCellSize = Data.InnerCellSize;
		Parameters.CellMin = Data.CellMin;
		Parameters.CellCountX = Data.CellCountX;
		Parameters.PreProjectionDisplacement = Data.PreProjectionDisplacement;
		Parameters.Ratio = Data.Ratio;
		Parameters.BoxCheckEnabled = Data.BoxCheckEnabled;
		Parameters.KeepZeroDensityPoints = Data.KeepZeroDensityPoints;
		Parameters.BoundsCheckEnabled = Data.BoundsCheckEnabled;
		Parameters.NeedsLocalTransformation = Data.NeedsLocalTransformation;
	}
}
