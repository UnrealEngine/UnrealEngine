// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CurvatureGenerator.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Baking/LayerStackGPUPrivate.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Dom/JsonObject.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ResourceSource.h"
#include "Serialization/JsonSerializer.h"
#include "ShaderParameterStruct.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_GENERATOR_SHADER_PATH "/Plugin/TextureSynthesis/Private/CurvatureGenerator.usf"

namespace
{
constexpr uint32 GeneratorThreadGroupSize = 8;
const TCHAR* const ScaleNames[] = {TEXT("sharp"), TEXT("fine"), TEXT("soft"), TEXT("medium"), TEXT("large"), TEXT("big"), TEXT("huge")};

class FGeneratorShaderBase : public FGlobalShader
{
public:
	FGeneratorShaderBase() = default;
	FGeneratorShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GeneratorThreadGroupSize);
	}
};
}

BEGIN_SHADER_PARAMETER_STRUCT(FGeneratorSharpParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Curvature)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, CombinedOut)
	SHADER_PARAMETER(float, Weight)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGeneratorSharpCS : public FGeneratorShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGeneratorSharpCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGeneratorSharpCS, FGeneratorShaderBase);
	using FParameters = FGeneratorSharpParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FGeneratorRowsParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Curvature)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, Taps)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float2>, FilteredRowsOut)
	SHADER_PARAMETER(int32, TapHalf)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGeneratorRowsCS : public FGeneratorShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGeneratorRowsCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGeneratorRowsCS, FGeneratorShaderBase);
	using FParameters = FGeneratorRowsParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FGeneratorColumnsParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, FilteredRows)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, Taps)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, CombinedIn)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, CombinedOut)
	SHADER_PARAMETER(int32, TapHalf)
	SHADER_PARAMETER(float, Background)
	SHADER_PARAMETER(float, Weight)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGeneratorColumnsCS : public FGeneratorShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGeneratorColumnsCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGeneratorColumnsCS, FGeneratorShaderBase);
	using FParameters = FGeneratorColumnsParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FGeneratorFinishParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, CombinedIn)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
	SHADER_PARAMETER(uint32, Mode)
	SHADER_PARAMETER(FVector2f, GlobalWindow)
	SHADER_PARAMETER(uint32, GlobalInvert)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisGeneratorFinishCS : public FGeneratorShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisGeneratorFinishCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisGeneratorFinishCS, FGeneratorShaderBase);
	using FParameters = FGeneratorFinishParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGeneratorSharpCS, TEXTURESYNTHESIS_GENERATOR_SHADER_PATH, "GeneratorSharpCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGeneratorRowsCS, TEXTURESYNTHESIS_GENERATOR_SHADER_PATH, "GeneratorRowsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGeneratorColumnsCS, TEXTURESYNTHESIS_GENERATOR_SHADER_PATH, "GeneratorColumnsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisGeneratorFinishCS, TEXTURESYNTHESIS_GENERATOR_SHADER_PATH, "GeneratorFinishCS", SF_Compute);

namespace UE::TextureSynthesis::Baking
{
namespace Private
{
bool FailGenerator(const FString& Message, FString& OutError)
{
	OutError = Message;
	return false;
}

bool ReadTaps(const IResourceSource& Source, const FString& Path, int32 Taps, TArray<float>& Out, FString& OutError)
{
	const FString Filename = Source.DescribeFile(Path);
	TArray<uint8> Bytes;
	FString ReadError;
	if (!Source.Read(Path, Bytes, ReadError))
	{
		return FailGenerator(FString::Printf(TEXT("Could not read %s: %s"), *Filename, *ReadError), OutError);
	}
	if (Taps <= 0 || Taps % 2 == 0 || Bytes.Num() != static_cast<int64>(Taps) * 2 * sizeof(float))
	{
		return FailGenerator(FString::Printf(TEXT("%s must hold an odd number of taps with two floats each; the manifest says %d."), *Filename, Taps), OutError);
	}
	Out.SetNumUninitialized(Taps * 2);
	FMemory::Memcpy(Out.GetData(), Bytes.GetData(), Bytes.Num());
	for (const float Value : Out)
	{
		if (!FMath::IsFinite(Value))
		{
			return FailGenerator(FString::Printf(TEXT("%s contains a non-finite value."), *Filename), OutError);
		}
	}
	return true;
}

bool LoadCurvatureGeneratorKernels(const IResourceSource& Source, const FString& Directory, FCurvatureGeneratorKernels& Out, FString& OutError)
{
	FString Text;
	FString ReadError;
	TSharedPtr<FJsonObject> Manifest;
	const FString ManifestPath = CombineResourcePath(Directory, TEXT("manifest.json"));
	const FString ManifestFile = Source.DescribeFile(ManifestPath);
	if (!ReadResourceText(Source, ManifestPath, Text, ReadError) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Manifest) || !Manifest.IsValid())
	{
		return FailGenerator(FString::Printf(TEXT("Could not read %s"), *ManifestFile), OutError);
	}
	const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
	const TSharedPtr<FJsonObject>* Scales = nullptr;
	FString Format;
	double SizeX = 0.0;
	double SizeY = 0.0;
	if (!Manifest->TryGetStringField(TEXT("format"), Format) || Format != TEXT("ts-curvature-generator-kernels"))
	{
		return FailGenerator(FString::Printf(TEXT("%s has the format \"%s\"; it must be ts-curvature-generator-kernels (format ids use the prefix ts-)."),
			*ManifestFile, *Format), OutError);
	}
	if (!Manifest->TryGetArrayField(TEXT("texture_size"), Size) || Size->Num() != 2 || !(*Size)[0].IsValid() || !(*Size)[1].IsValid()
		|| !(*Size)[0]->TryGetNumber(SizeX) || !(*Size)[1]->TryGetNumber(SizeY) || !(SizeX >= 1.0 && SizeX <= 16384.0) || !(SizeY >= 1.0 && SizeY <= 16384.0)
		|| SizeX != FMath::FloorToDouble(SizeX) || SizeY != FMath::FloorToDouble(SizeY) || !Manifest->TryGetObjectField(TEXT("scales"), Scales))
	{
		return FailGenerator(FString::Printf(TEXT("%s is not a curvature generator kernel manifest."), *ManifestFile), OutError);
	}
	Out.TextureSize = FIntPoint(static_cast<int32>(SizeX), static_cast<int32>(SizeY));
	for (int32 Scale = static_cast<int32>(ECurvatureScale::Fine); Scale < static_cast<int32>(ECurvatureScale::Count); ++Scale)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		if (!(*Scales)->TryGetObjectField(ScaleNames[Scale], Entry))
		{
			return FailGenerator(FString::Printf(TEXT("%s has no scale %s."), *ManifestFile, ScaleNames[Scale]), OutError);
		}
		FCurvatureGeneratorKernels::FScale& Target = Out.Scales[Scale];
		// Every field of a scale is required. A missing field or a field of another JSON type fails with the scale name.
		double Background = 0.0;
		double RowsTaps = 0.0;
		double ColumnsTaps = 0.0;
		FString RowsFile;
		FString ColumnsFile;
		if (!(*Entry)->TryGetNumberField(TEXT("background"), Background) || !FMath::IsFinite(Background)
			|| !(*Entry)->TryGetStringField(TEXT("rows_file"), RowsFile) || !(*Entry)->TryGetStringField(TEXT("columns_file"), ColumnsFile)
			|| !(*Entry)->TryGetNumberField(TEXT("rows_taps"), RowsTaps) || !(*Entry)->TryGetNumberField(TEXT("columns_taps"), ColumnsTaps)
			|| !(RowsTaps >= 1.0 && RowsTaps <= 65536.0) || !(ColumnsTaps >= 1.0 && ColumnsTaps <= 65536.0)
			|| RowsTaps != FMath::FloorToDouble(RowsTaps) || ColumnsTaps != FMath::FloorToDouble(ColumnsTaps))
		{
			return FailGenerator(FString::Printf(TEXT("The scale %s of %s needs the number background, the texts rows_file and columns_file, and the whole numbers rows_taps and columns_taps from 1 to 65536."),
				ScaleNames[Scale], *ManifestFile), OutError);
		}
		Target.Background = static_cast<float>(Background);
		if (!ReadTaps(Source, CombineResourcePath(Directory, RowsFile), static_cast<int32>(RowsTaps), Target.Rows, OutError)
			|| !ReadTaps(Source, CombineResourcePath(Directory, ColumnsFile), static_cast<int32>(ColumnsTaps), Target.Columns, OutError))
		{
			return false;
		}
		if (Target.Rows.Num() / 2 > Out.TextureSize.X || Target.Columns.Num() / 2 > Out.TextureSize.Y)
		{
			return FailGenerator(FString::Printf(TEXT("The %s filter of %s is wider than the texture."), ScaleNames[Scale], *ManifestFile), OutError);
		}
	}
	return true;
}

FRDGBufferRef AddCurvatureGeneratorPasses(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef Curvature, FIntPoint Size, const FMaskOperation& Op,
	const FCurvatureGeneratorKernels& Kernels, const FString& LayerName)
{
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisGeneratorSharpCS> SharpShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisGeneratorRowsCS> RowsShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisGeneratorColumnsCS> ColumnsShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisGeneratorFinishCS> FinishShader(ShaderMap);
	const int32 NumTexels = Size.X * Size.Y;
	const FIntVector Groups = FComputeShaderUtils::GetGroupCount(Size, GeneratorThreadGroupSize);
	const auto UploadTaps = [&GraphBuilder](const TArray<float>& Taps, const TCHAR* Name)
	{
		return GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, Name, sizeof(FVector2f), Taps.Num() / 2, Taps.GetData(), Taps.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy));
	};

	// The base with the Sharp scale.
	FRDGBufferRef Combined = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumTexels), TEXT("TextureSynthesis.CurvatureGenerator.Combined"));
	{
		FGeneratorSharpParameters* Parameters = GraphBuilder.AllocParameters<FGeneratorSharpParameters>();
		Parameters->TextureSize = Size;
		Parameters->Curvature = Curvature;
		Parameters->CombinedOut = GraphBuilder.CreateUAV(Combined);
		Parameters->Weight = Op.CurvatureWeights[static_cast<int32>(ECurvatureScale::Sharp)];
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.CurvatureSharp", *LayerName), ERDGPassFlags::Compute, SharpShader, Parameters, Groups);
	}

	// The filtered scales in blend order; a scale with weight 0 leaves the result unchanged and is skipped.
	for (int32 Scale = static_cast<int32>(ECurvatureScale::Fine); Scale < static_cast<int32>(ECurvatureScale::Count); ++Scale)
	{
		const float Weight = Op.CurvatureWeights[Scale];
		if (Weight == 0.0f)
		{
			continue;
		}
		const FCurvatureGeneratorKernels::FScale& Filter = Kernels.Scales[Scale];
		const FRDGBufferRef Rows = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector2f), NumTexels), TEXT("TextureSynthesis.CurvatureGenerator.FilteredRows"));
		{
			FGeneratorRowsParameters* Parameters = GraphBuilder.AllocParameters<FGeneratorRowsParameters>();
			Parameters->TextureSize = Size;
			Parameters->Curvature = Curvature;
			Parameters->Taps = UploadTaps(Filter.Rows, TEXT("TextureSynthesis.CurvatureGenerator.RowTaps"));
			Parameters->FilteredRowsOut = GraphBuilder.CreateUAV(Rows);
			Parameters->TapHalf = Filter.Rows.Num() / 4;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Curvature%sRows", *LayerName, ScaleNames[Scale]), ERDGPassFlags::Compute, RowsShader, Parameters, Groups);
		}
		const FRDGBufferRef Next = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumTexels), TEXT("TextureSynthesis.CurvatureGenerator.Combined"));
		{
			FGeneratorColumnsParameters* Parameters = GraphBuilder.AllocParameters<FGeneratorColumnsParameters>();
			Parameters->TextureSize = Size;
			Parameters->FilteredRows = GraphBuilder.CreateSRV(Rows);
			Parameters->Taps = UploadTaps(Filter.Columns, TEXT("TextureSynthesis.CurvatureGenerator.ColumnTaps"));
			Parameters->CombinedIn = GraphBuilder.CreateSRV(Combined);
			Parameters->CombinedOut = GraphBuilder.CreateUAV(Next);
			Parameters->TapHalf = Filter.Columns.Num() / 4;
			Parameters->Background = Filter.Background;
			Parameters->Weight = Weight;
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Curvature%sColumns", *LayerName, ScaleNames[Scale]), ERDGPassFlags::Compute, ColumnsShader, Parameters, Groups);
		}
		Combined = Next;
	}

	// Mode, global level and invert.
	const FRDGBufferRef Mask = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumTexels), TEXT("TextureSynthesis.LayerStack.Mask.CurvatureGenerator"));
	{
		FGeneratorFinishParameters* Parameters = GraphBuilder.AllocParameters<FGeneratorFinishParameters>();
		Parameters->TextureSize = Size;
		Parameters->CombinedIn = GraphBuilder.CreateSRV(Combined);
		Parameters->MaskOut = GraphBuilder.CreateUAV(Mask);
		Parameters->Mode = static_cast<uint32>(Op.CurvatureMode);
		Parameters->GlobalWindow = GeneratorWindow(Op.GlobalBalance, Op.GlobalContrast);
		Parameters->GlobalInvert = Op.bGlobalInvert ? 1 : 0;
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.CurvatureFinish", *LayerName), ERDGPassFlags::Compute, FinishShader, Parameters, Groups);
	}
	return Mask;
}
}

TSharedPtr<const FCurvatureGeneratorKernels> LoadCurvatureGeneratorKernels(const IResourceSource& Source, const FString& Directory, FString& OutError)
{
	TSharedPtr<FCurvatureGeneratorKernels> Loaded = MakeShared<FCurvatureGeneratorKernels>();
	if (!Private::LoadCurvatureGeneratorKernels(Source, Directory, *Loaded, OutError))
	{
		return nullptr;
	}
	return Loaded;
}

TSharedPtr<const FCurvatureGeneratorKernels> GetDefaultCurvatureGeneratorKernels(FString& OutError)
{
	// The kernels serve only the source they were read from while it lives and is current, so that a re-import of the
	// default config asset, or another override folder, reads the new kernels. The lock is never re-entered.
	static UE::FMutex Lock;
	static TWeakPtr<const IResourceSource> LoadedFrom;
	static TSharedPtr<const FCurvatureGeneratorKernels> Default;
	// Resolved before the lock: on the game thread the resolve may load the default config asset.
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(OutError);
	if (!Source.IsValid())
	{
		return nullptr;
	}
	const auto FindCurrent = [&Source]() -> TSharedPtr<const FCurvatureGeneratorKernels>
	{
		return Default.IsValid() && LoadedFrom.Pin() == Source && Source->IsCurrent() ? Default : nullptr;
	};
	{
		UE::TUniqueLock ScopeLock(Lock);
		if (const TSharedPtr<const FCurvatureGeneratorKernels> Found = FindCurrent())
		{
			return Found;
		}
	}
	// Read without the lock; when two threads read one new source, the first kernels stored are kept.
	const TSharedRef<FCurvatureGeneratorKernels> Loaded = MakeShared<FCurvatureGeneratorKernels>();
	if (!Private::LoadCurvatureGeneratorKernels(*Source, TEXT("CurvatureGenerator"), *Loaded, OutError))
	{
		return nullptr;
	}
	UE::TUniqueLock ScopeLock(Lock);
	if (const TSharedPtr<const FCurvatureGeneratorKernels> Found = FindCurrent())
	{
		return Found;
	}
	// A source replaced meanwhile gets its kernels, but does not evict the current source's.
	if (!Source->IsCurrent())
	{
		return Loaded;
	}
	Default = Loaded;
	LoadedFrom = Source;
	return Loaded;
}
}
