// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/ImageResize.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_RESIZE_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/ImageResize.usf"

namespace
{
class FResizeShaderBase : public FGlobalShader
{
public:
	FResizeShaderBase() = default;
	FResizeShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), UE::TextureSynthesis::Stylization::StylizationThreadGroupSize);
	}
};
}

BEGIN_SHADER_PARAMETER_STRUCT(FCubicHorizontalParameters, )
	SHADER_PARAMETER(FIntPoint, InputSize)
	SHADER_PARAMETER(FIntPoint, OutputSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Input)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int>, ColumnStart)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int4>, ColumnWeights)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<int4>, Rows)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisCubicHorizontalCS : public FResizeShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisCubicHorizontalCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisCubicHorizontalCS, FResizeShaderBase);
	using FParameters = FCubicHorizontalParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FCubicVerticalParameters, )
	SHADER_PARAMETER(FIntPoint, InputSize)
	SHADER_PARAMETER(FIntPoint, OutputSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int4>, RowSums)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int>, RowStart)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int4>, RowWeights)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Output)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisCubicVerticalCS : public FResizeShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisCubicVerticalCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisCubicVerticalCS, FResizeShaderBase);
	using FParameters = FCubicVerticalParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisCubicHorizontalCS, TEXTURESYNTHESIS_RESIZE_SHADER_PATH, "CubicHorizontalCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisCubicVerticalCS, TEXTURESYNTHESIS_RESIZE_SHADER_PATH, "CubicVerticalCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
/** OpenCV's saturate_cast<short>(float): cvRound, which rounds halves to even, then the short range. */
int32 SaturateShort(float Value)
{
	return FMath::Clamp(static_cast<int32>(FMath::RoundHalfToEven(Value)), -32768, 32767);
}

template <typename T>
FRDGBufferSRVRef UploadTable(FRDGBuilder& GraphBuilder, const TArray<T>& Values, const TCHAR* Name)
{
	T* Data = GraphBuilder.AllocPODArray<T>(Values.Num());
	FMemory::Memcpy(Data, Values.GetData(), Values.Num() * sizeof(T));
	return GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, Name, sizeof(T), Values.Num(), Data, Values.Num() * sizeof(T), ERDGInitialDataFlags::NoCopy));
}
}

FCubicResizeTable BuildCubicResizeTable(int32 InputSize, int32 OutputSize)
{
	check(InputSize > 0 && OutputSize > 0);
	FCubicResizeTable Table;
	Table.Start.SetNumUninitialized(OutputSize);
	Table.Weights.SetNumUninitialized(OutputSize);
	const double Scale = static_cast<double>(InputSize) / OutputSize;
	// interpolateCubic in OpenCV's resize.cpp, in float32 with A = -0.75.
	const float A = -0.75f;
	for (int32 Destination = 0; Destination < OutputSize; ++Destination)
	{
		float Fx = static_cast<float>((Destination + 0.5) * Scale - 0.5);
		const int32 Sx = FMath::FloorToInt32(Fx);
		Fx -= Sx;
		float Coefficients[4];
		Coefficients[0] = ((A * (Fx + 1) - 5 * A) * (Fx + 1) + 8 * A) * (Fx + 1) - 4 * A;
		Coefficients[1] = ((A + 2) * Fx - (A + 3)) * Fx * Fx + 1;
		Coefficients[2] = ((A + 2) * (1 - Fx) - (A + 3)) * (1 - Fx) * (1 - Fx) + 1;
		Coefficients[3] = 1.f - Coefficients[0] - Coefficients[1] - Coefficients[2];
		Table.Start[Destination] = Sx - 1;
		Table.Weights[Destination] = FIntVector4(Private::SaturateShort(Coefficients[0] * 2048), Private::SaturateShort(Coefficients[1] * 2048),
			Private::SaturateShort(Coefficients[2] * 2048), Private::SaturateShort(Coefficients[3] * 2048));
	}
	return Table;
}

FRDGImage AddCubicResizePasses(FRDGBuilder& GraphBuilder, const FRDGImage& InputBytes, FIntPoint OutputSize, const TCHAR* Name)
{
	check(InputBytes.IsValid() && InputBytes.Values == EImageValues::Bytes && OutputSize.X > 0 && OutputSize.Y > 0);
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisCubicHorizontalCS> HorizontalShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisCubicVerticalCS> VerticalShader(ShaderMap);
	const FCubicResizeTable Columns = BuildCubicResizeTable(InputBytes.Size.X, OutputSize.X);
	const FCubicResizeTable RowTable = BuildCubicResizeTable(InputBytes.Size.Y, OutputSize.Y);
	const FRDGBufferRef Rows = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FIntVector4), InputBytes.Size.Y * OutputSize.X), TEXT("TextureSynthesis.Resize.Rows"));
	{
		FCubicHorizontalParameters* Parameters = GraphBuilder.AllocParameters<FCubicHorizontalParameters>();
		Parameters->InputSize = InputBytes.Size;
		Parameters->OutputSize = OutputSize;
		Parameters->Input = GraphBuilder.CreateSRV(InputBytes.Buffer);
		Parameters->ColumnStart = Private::UploadTable(GraphBuilder, Columns.Start, TEXT("TextureSynthesis.Resize.ColumnStart"));
		Parameters->ColumnWeights = Private::UploadTable(GraphBuilder, Columns.Weights, TEXT("TextureSynthesis.Resize.ColumnWeights"));
		Parameters->Rows = GraphBuilder.CreateUAV(Rows);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.Horizontal", Name), ERDGPassFlags::Compute, HorizontalShader, Parameters,
			TexelGroupCount(FIntPoint(OutputSize.X, InputBytes.Size.Y)));
	}
	const FRDGImage Output = CreateImage(GraphBuilder, OutputSize, EImageValues::Bytes, Name);
	{
		FCubicVerticalParameters* Parameters = GraphBuilder.AllocParameters<FCubicVerticalParameters>();
		Parameters->InputSize = InputBytes.Size;
		Parameters->OutputSize = OutputSize;
		Parameters->RowSums = GraphBuilder.CreateSRV(Rows);
		Parameters->RowStart = Private::UploadTable(GraphBuilder, RowTable.Start, TEXT("TextureSynthesis.Resize.RowStart"));
		Parameters->RowWeights = Private::UploadTable(GraphBuilder, RowTable.Weights, TEXT("TextureSynthesis.Resize.RowWeights"));
		Parameters->Output = GraphBuilder.CreateUAV(Output.Buffer);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s.Vertical", Name), ERDGPassFlags::Compute, VerticalShader, Parameters, TexelGroupCount(OutputSize));
	}
	return Output;
}
}
