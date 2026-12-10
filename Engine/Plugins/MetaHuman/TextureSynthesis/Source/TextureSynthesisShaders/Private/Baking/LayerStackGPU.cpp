// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/LayerStackGPU.h"

#include "Baking/GraphStepsPrivate.h"
#include "Baking/LayerStackGPUPrivate.h"
#include "Baking/LightingBakeGPUPrivate.h"
#include "CoreGlobals.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Baking/GraphSteps.h"
#include "CurvatureGenerator.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_STACK_SHADER_PATH "/Plugin/TextureSynthesis/Private/LayerStack.usf"

namespace
{
constexpr uint32 StackThreadGroupSize = 8;

class FStackShaderBase : public FGlobalShader
{
public:
	FStackShaderBase() = default;
	FStackShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::TextureSynthesis::ShouldCompileTextureSynthesisShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), StackThreadGroupSize);
	}
};
}

BEGIN_SHADER_PARAMETER_STRUCT(FMaskGeneratorParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, AmbientOcclusion)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
	SHADER_PARAMETER(FVector4f, GeneratorLevels)
	SHADER_PARAMETER(uint32, GeneratorAOInvert)
	SHADER_PARAMETER(uint32, GeneratorGlobalInvert)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisMaskAOGeneratorCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskAOGeneratorCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskAOGeneratorCS, FStackShaderBase);
	using FParameters = FMaskGeneratorParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FMaskBlurParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, MaskIn)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Kernel)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
	SHADER_PARAMETER(FIntPoint, KernelRadius)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisMaskBlurCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskBlurCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskBlurCS, FStackShaderBase);
	using FParameters = FMaskBlurParameters;
};

// The tiled blur: 16 x 16 threads per group and a tile of up to 8192 floats (32 KiB of group-shared memory), which holds
// the kernels of the presets (up to 77 x 39 taps) with room to spare.
namespace
{
constexpr int32 BlurGroupSize = 16;
constexpr int32 BlurTileCapacity = 8192;
}

class FTextureSynthesisMaskBlurTiledCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskBlurTiledCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskBlurTiledCS, FStackShaderBase);
	using FParameters = FMaskBlurParameters;

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FStackShaderBase::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("BLUR_GROUP_SIZE"), BlurGroupSize);
		OutEnvironment.SetDefine(TEXT("BLUR_TILE_CAPACITY"), BlurTileCapacity);
	}
};

BEGIN_SHADER_PARAMETER_STRUCT(FMaskResampleParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER(FIntPoint, SourceSize)
	SHADER_PARAMETER(uint32, Divisor)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, MaskIn)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisMaskReduceCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskReduceCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskReduceCS, FStackShaderBase);
	using FParameters = FMaskResampleParameters;
};

class FTextureSynthesisMaskEnlargeCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskEnlargeCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskEnlargeCS, FStackShaderBase);
	using FParameters = FMaskResampleParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FMaskLevelsParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, MaskIn)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
	SHADER_PARAMETER(float, LevelsInputMin)
	SHADER_PARAMETER(float, LevelsInputMax)
	SHADER_PARAMETER(float, LevelsGamma)
	SHADER_PARAMETER(float, LevelsOutputMin)
	SHADER_PARAMETER(float, LevelsOutputMax)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisMaskLevelsCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskLevelsCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskLevelsCS, FStackShaderBase);
	using FParameters = FMaskLevelsParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FMaskStrokesParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, MaskIn)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, StrokeAlpha)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, StrokePremultiplied)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, MaskOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisMaskSubtractStrokesCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskSubtractStrokesCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskSubtractStrokesCS, FStackShaderBase);
	using FParameters = FMaskStrokesParameters;
};

class FTextureSynthesisMaskNormalStrokesCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisMaskNormalStrokesCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisMaskNormalStrokesCS, FStackShaderBase);
	using FParameters = FMaskStrokesParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FLayerBlendParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CompositeIn)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LayerMask)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CompositeOut)
	SHADER_PARAMETER(FVector4f, LayerColorLinear)
	SHADER_PARAMETER(float, LayerOpacity)
	SHADER_PARAMETER(uint32, LayerBlend)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisLayerBlendCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisLayerBlendCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisLayerBlendCS, FStackShaderBase);
	using FParameters = FLayerBlendParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FStackFinishParameters, )
	SHADER_PARAMETER(FIntPoint, TextureSize)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, CompositeIn)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, CompositeOut)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisStackFinishCS : public FStackShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisStackFinishCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisStackFinishCS, FStackShaderBase);
	using FParameters = FStackFinishParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskAOGeneratorCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskAOGeneratorCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskBlurCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskBlurCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskBlurTiledCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskBlurTiledCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskReduceCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskReduceCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskEnlargeCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskEnlargeCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskLevelsCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskLevelsCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskSubtractStrokesCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskSubtractStrokesCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisMaskNormalStrokesCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "MaskNormalStrokesCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisLayerBlendCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "LayerBlendCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisStackFinishCS, TEXTURESYNTHESIS_STACK_SHADER_PATH, "StackFinishCS", SF_Compute);

namespace UE::TextureSynthesis::Baking
{
namespace Private
{
FVector2f GeneratorWindow(float Balance, float Contrast)
{
	const float Width = (1.0f - FMath::Abs(2.0f * Balance - 1.0f)) * (1.0f - Contrast);
	return FVector2f(1.0f - Balance, FMath::Max(Width, 1.0e-6f));
}

FRDGBufferSRVRef UploadFloats(FRDGBuilder& GraphBuilder, const TArray<float>& Values, const TCHAR* Name)
{
	return GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, Name, sizeof(float), Values.Num(), Values.GetData(), Values.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy));
}

FRDGBufferRef CreateMask(FRDGBuilder& GraphBuilder, FIntPoint Size, const TCHAR* Name)
{
	return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(float), Size.X * Size.Y), Name);
}

FRDGBufferRef CreateComposite(FRDGBuilder& GraphBuilder, FIntPoint Size, const TCHAR* Name)
{
	return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Size.X * Size.Y), Name);
}

FIntVector Groups(FIntPoint Size)
{
	return FComputeShaderUtils::GetGroupCount(Size, StackThreadGroupSize);
}
}

bool FLayerStackSettings::Validate(FIntPoint TextureSize, FString& OutError) const
{
	const int64 NumTexels = static_cast<int64>(TextureSize.X) * TextureSize.Y;
	if (TextureSize.X <= 0 || TextureSize.Y <= 0)
	{
		OutError = TEXT("The layer stack needs a positive texture size.");
		return false;
	}
	for (const FPainterLayer& Layer : Layers)
	{
		if (!Layer.bVisible)
		{
			continue;
		}
		if (Layer.Mask.Num() == 0)
		{
			OutError = FString::Printf(TEXT("Layer %s has no mask operation."), *Layer.Name);
			return false;
		}
		if (!FMath::IsFinite(Layer.Opacity) || Layer.Opacity < 0.0f || Layer.Opacity > 1.0f)
		{
			OutError = FString::Printf(TEXT("Layer %s needs an opacity between 0 and 1."), *Layer.Name);
			return false;
		}
		for (int32 Index = 0; Index < Layer.Mask.Num(); ++Index)
		{
			const FMaskOperation& Op = Layer.Mask[Index];
			switch (Op.Type)
			{
			case EMaskOperation::Blur:
				if (Op.KernelSize.X <= 0 || Op.KernelSize.Y <= 0 || Op.KernelSize.X % 2 == 0 || Op.KernelSize.Y % 2 == 0 || Op.Kernel.Num() != Op.KernelSize.X * Op.KernelSize.Y)
				{
					OutError = FString::Printf(TEXT("Layer %s: the blur kernel needs odd dimensions and one weight per tap."), *Layer.Name);
					return false;
				}
				break;
			case EMaskOperation::SubtractStrokes:
			case EMaskOperation::NormalStrokes:
				if (Op.Alpha.Num() != NumTexels || Op.Premultiplied.Num() != NumTexels)
				{
					OutError = FString::Printf(TEXT("Layer %s: the stroke maps need one value per texel."), *Layer.Name);
					return false;
				}
				break;
			case EMaskOperation::Bitmap:
				if (Op.Bitmap.Num() != NumTexels)
				{
					OutError = FString::Printf(TEXT("Layer %s: the bitmap mask needs one value per texel."), *Layer.Name);
					return false;
				}
				break;
			case EMaskOperation::Levels:
				if (!(Op.InputMax > Op.InputMin))
				{
					OutError = FString::Printf(TEXT("Layer %s: Levels needs input max above input min."), *Layer.Name);
					return false;
				}
				if (!(Op.Gamma > 0.0f) || !FMath::IsFinite(Op.Gamma))
				{
					OutError = FString::Printf(TEXT("Layer %s: Levels gamma must be positive."), *Layer.Name);
					return false;
				}
				break;
			case EMaskOperation::CurvatureGenerator:
				if (Op.CurvatureMode != 1 && Op.CurvatureMode != 2 && Op.CurvatureMode != 4)
				{
					OutError = FString::Printf(TEXT("Layer %s: curvature mode %d is not measured; modes 1, 2 and 4 are."), *Layer.Name, Op.CurvatureMode);
					return false;
				}
				if (Op.CurvatureContrast != 0.0f || Op.CurvatureBrightness != 0.0f || Op.bCurvatureInvert)
				{
					OutError = FString::Printf(TEXT("Layer %s: curvature contrast, brightness and invert are not measured and must stay off."), *Layer.Name);
					return false;
				}
				for (const float Weight : Op.CurvatureWeights)
				{
					if (!FMath::IsFinite(Weight) || Weight < 0.0f || Weight > 1.0f)
					{
						OutError = FString::Printf(TEXT("Layer %s: the curvature scale weights must lie in 0 to 1."), *Layer.Name);
						return false;
					}
				}
				if (!CurvatureKernels.IsValid() || CurvatureKernels->TextureSize != TextureSize)
				{
					OutError = FString::Printf(TEXT("Layer %s: the curvature generator needs kernels measured at %d x %d."), *Layer.Name, TextureSize.X, TextureSize.Y);
					return false;
				}
				break;
			default:
				break;
			}
			if ((Op.Type == EMaskOperation::Blur || Op.Type == EMaskOperation::Levels || Op.Type == EMaskOperation::SubtractStrokes || Op.Type == EMaskOperation::NormalStrokes) && Index == 0)
			{
				OutError = FString::Printf(TEXT("Layer %s: the first mask operation must produce a mask."), *Layer.Name);
				return false;
			}
		}
	}
	return true;
}

bool FLayerStackSettings::UsesCurvature() const
{
	for (const FPainterLayer& Layer : Layers)
	{
		if (Layer.bVisible && Layer.Mask.ContainsByPredicate([](const FMaskOperation& Op) { return Op.Type == EMaskOperation::CurvatureGenerator; }))
		{
			return true;
		}
	}
	return false;
}

FRDGBufferRef AddLayerBlendPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FRDGBufferRef Composite, FRDGBufferRef Mask, const FString& LayerName, const FVector3f& DisplayColor,
	float Opacity, EPainterBlend Blend)
{
	using namespace Private;
	const TShaderMapRef<FTextureSynthesisLayerBlendCS> BlendShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGBufferRef Next = CreateComposite(GraphBuilder, Size, TEXT("TextureSynthesis.LayerStack.Composite"));
	FLayerBlendParameters* Parameters = GraphBuilder.AllocParameters<FLayerBlendParameters>();
	Parameters->TextureSize = Size;
	Parameters->CompositeIn = GraphBuilder.CreateSRV(Composite);
	Parameters->LayerMask = GraphBuilder.CreateSRV(Mask);
	Parameters->CompositeOut = GraphBuilder.CreateUAV(Next);
	Parameters->LayerColorLinear = FVector4f(static_cast<float>(SRGBDisplayToLinear(DisplayColor.X)), static_cast<float>(SRGBDisplayToLinear(DisplayColor.Y)),
		static_cast<float>(SRGBDisplayToLinear(DisplayColor.Z)), 0.0f);
	Parameters->LayerOpacity = Opacity;
	Parameters->LayerBlend = static_cast<uint32>(Blend);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Blend", *LayerName), ERDGPassFlags::Compute, BlendShader, Parameters, Groups(Size));
	return Next;
}

FRDGBufferRef AddLayerStackFinishPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FRDGBufferRef Composite)
{
	using namespace Private;
	const TShaderMapRef<FTextureSynthesisStackFinishCS> FinishShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	// Display values.
	const FRDGBufferRef Color = CreateComposite(GraphBuilder, Size, TEXT("TextureSynthesis.LayerStack.Color"));
	FStackFinishParameters* Parameters = GraphBuilder.AllocParameters<FStackFinishParameters>();
	Parameters->TextureSize = Size;
	Parameters->CompositeIn = GraphBuilder.CreateSRV(Composite);
	Parameters->CompositeOut = GraphBuilder.CreateUAV(Color);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.Finish"), ERDGPassFlags::Compute, FinishShader, Parameters, Groups(Size));
	return Color;
}

void ResampleBlurKernel(const TArray<float>& Kernel, FIntPoint KernelSize, int32 Divisor, TArray<float>& OutKernel, FIntPoint& OutKernelSize)
{
	check(Divisor >= 1 && KernelSize.X % 2 == 1 && KernelSize.Y % 2 == 1 && Kernel.Num() == KernelSize.X * KernelSize.Y);
	if (Divisor == 1)
	{
		OutKernel = Kernel;
		OutKernelSize = KernelSize;
		return;
	}
	// Tap k at full size lies at k / Divisor reduced taps from the center; it goes to the two nearest reduced taps.
	const FIntPoint Radius(KernelSize.X / 2, KernelSize.Y / 2);
	const FIntPoint ReducedRadius(FMath::DivideAndRoundUp(Radius.X, Divisor), FMath::DivideAndRoundUp(Radius.Y, Divisor));
	OutKernelSize = FIntPoint(2 * ReducedRadius.X + 1, 2 * ReducedRadius.Y + 1);
	TArray<double> Sums;
	Sums.SetNumZeroed(OutKernelSize.X * OutKernelSize.Y);
	const auto Spread = [Divisor](int32 Offset, int32 OutLow[2], double OutWeight[2])
	{
		const int32 Low = Offset >= 0 ? Offset / Divisor : -((-Offset + Divisor - 1) / Divisor);
		const double Fraction = static_cast<double>(Offset - Low * Divisor) / Divisor;
		OutLow[0] = Low;
		OutLow[1] = Low + 1;
		OutWeight[0] = 1.0 - Fraction;
		OutWeight[1] = Fraction;
	};
	for (int32 Y = -Radius.Y; Y <= Radius.Y; ++Y)
	{
		int32 RowTaps[2];
		double RowWeights[2];
		Spread(Y, RowTaps, RowWeights);
		for (int32 X = -Radius.X; X <= Radius.X; ++X)
		{
			int32 ColumnTaps[2];
			double ColumnWeights[2];
			Spread(X, ColumnTaps, ColumnWeights);
			const double Value = Kernel[(Y + Radius.Y) * KernelSize.X + (X + Radius.X)];
			for (int32 J = 0; J < 2; ++J)
			{
				for (int32 I = 0; I < 2; ++I)
				{
					const double Weight = RowWeights[J] * ColumnWeights[I];
					if (Weight > 0.0)
					{
						Sums[(RowTaps[J] + ReducedRadius.Y) * OutKernelSize.X + (ColumnTaps[I] + ReducedRadius.X)] += Value * Weight;
					}
				}
			}
		}
	}
	OutKernel.SetNumUninitialized(Sums.Num());
	for (int32 Index = 0; Index < Sums.Num(); ++Index)
	{
		OutKernel[Index] = static_cast<float>(Sums[Index]);
	}
}

FLayerStackGPUImages::~FLayerStackGPUImages()
{
	TArray<TRefCountPtr<FRDGPooledBuffer>> Buffers;
	for (const TUniquePtr<FEntry>& Entry : Entries)
	{
		if (Entry->Pooled.IsValid())
		{
			Buffers.Add(MoveTemp(Entry->Pooled));
		}
	}
	ReleasePooledBuffersOnRenderThread(MoveTemp(Buffers));
}

FRDGBufferRef FLayerStackGPUImages::Get(FRDGBuilder& GraphBuilder, const TArray<float>& Values, const TCHAR* Name)
{
	check(IsInRenderingThread());
	int32 EntryIndex = INDEX_NONE;
	if (const int32* Found = EntryOfData.Find(Values.GetData()))
	{
		EntryIndex = *Found;
	}
	else
	{
		// The preset holds a copy of an image per operation that reads it; equal copies share one entry.
		EntryIndex = Entries.IndexOfByPredicate([&Values](const TUniquePtr<FEntry>& Entry)
		{
			return Entry->Source->Num() == Values.Num() && FMemory::Memcmp(Entry->Source->GetData(), Values.GetData(), Values.Num() * sizeof(float)) == 0;
		});
		if (EntryIndex == INDEX_NONE)
		{
			EntryIndex = Entries.Add(MakeUnique<FEntry>());
			Entries[EntryIndex]->Source = &Values;
		}
		EntryOfData.Add(Values.GetData(), EntryIndex);
	}
	FEntry& Entry = *Entries[EntryIndex];
	if (Entry.Pooled.IsValid())
	{
		return GraphBuilder.RegisterExternalBuffer(Entry.Pooled);
	}
	if (Entry.PendingGraph == &GraphBuilder)
	{
		return Entry.PendingBuffer;
	}
	const TArray<float>& Source = *Entry.Source;
	const FRDGBufferRef Buffer = CreateStructuredBuffer(GraphBuilder, Name, sizeof(float), Source.Num(), Source.GetData(), Source.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy);
	GraphBuilder.QueueBufferExtraction(Buffer, &Entry.Pooled);
	Entry.PendingGraph = &GraphBuilder;
	Entry.PendingBuffer = Buffer;
	FEntry* EntryPointer = &Entry;
	GraphBuilder.AddPostExecuteCallback([EntryPointer]()
	{
		check(IsInRenderingThread());
		EntryPointer->PendingGraph = nullptr;
		EntryPointer->PendingBuffer = nullptr;
	});
	return Buffer;
}

FRDGBufferRef AddLayerMaskPasses(FRDGBuilder& GraphBuilder, const FLightingBakeRDGInputs& Inputs, const FLayerStackSettings& Settings, const FPainterLayer& Layer,
	const FLayerMaskChainOptions& Options)
{
	using namespace Private;
	const int32 BlurResolutionDivisor = Options.BlurResolutionDivisor;
	const FIntPoint FullSize = Inputs.Size;
	check(BlurResolutionDivisor >= 1 && FullSize.X % BlurResolutionDivisor == 0 && FullSize.Y % BlurResolutionDivisor == 0);
	const FIntPoint ReducedSize(FullSize.X / BlurResolutionDivisor, FullSize.Y / BlurResolutionDivisor);
	// The size of the current mask: the full size, or the reduced size inside a run of blurs and Levels.
	FIntPoint Size = FullSize;
	// The stroke and bitmap images: kept on the GPU by the preset's image cache, or uploaded for this graph.
	const auto Image = [&GraphBuilder, &Options](const TArray<float>& Values, const TCHAR* Name)
	{
		return Options.Images ? Options.Images->Get(GraphBuilder, Values, Name)
			: CreateStructuredBuffer(GraphBuilder, Name, sizeof(float), Values.Num(), Values.GetData(), Values.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy);
	};
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	const TShaderMapRef<FTextureSynthesisMaskAOGeneratorCS> GeneratorShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskBlurCS> BlurShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskBlurTiledCS> BlurTiledShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskLevelsCS> LevelsShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskSubtractStrokesCS> StrokesShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskNormalStrokesCS> NormalStrokesShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskReduceCS> ReduceShader(ShaderMap);
	const TShaderMapRef<FTextureSynthesisMaskEnlargeCS> EnlargeShader(ShaderMap);
	{
		FRDGBufferRef Mask = nullptr;
		// Into the reduced size before a blur.
		const auto Reduce = [&]()
		{
			const FRDGBufferRef Next = CreateMask(GraphBuilder, ReducedSize, TEXT("TextureSynthesis.LayerStack.Mask.Reduced"));
			FMaskResampleParameters* Parameters = GraphBuilder.AllocParameters<FMaskResampleParameters>();
			Parameters->TextureSize = ReducedSize;
			Parameters->SourceSize = FullSize;
			Parameters->Divisor = static_cast<uint32>(BlurResolutionDivisor);
			Parameters->MaskIn = GraphBuilder.CreateSRV(Mask);
			Parameters->MaskOut = GraphBuilder.CreateUAV(Next);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Reduce", *Layer.Name), ERDGPassFlags::Compute, ReduceShader, Parameters,
				Groups(ReducedSize));
			Mask = Next;
			Size = ReducedSize;
		};
		// Back to the full size before an operation that does not run reduced, and at the end of the chain.
		const auto EnlargeIfReduced = [&]()
		{
			if (Size != FullSize)
			{
				const FRDGBufferRef Next = CreateMask(GraphBuilder, FullSize, TEXT("TextureSynthesis.LayerStack.Mask.Enlarged"));
				FMaskResampleParameters* Parameters = GraphBuilder.AllocParameters<FMaskResampleParameters>();
				Parameters->TextureSize = FullSize;
				Parameters->SourceSize = Size;
				Parameters->Divisor = static_cast<uint32>(BlurResolutionDivisor);
				Parameters->MaskIn = GraphBuilder.CreateSRV(Mask);
				Parameters->MaskOut = GraphBuilder.CreateUAV(Next);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Enlarge", *Layer.Name), ERDGPassFlags::Compute, EnlargeShader, Parameters,
					Groups(FullSize));
				Mask = Next;
				Size = FullSize;
			}
		};
		for (const FMaskOperation& Op : Layer.Mask)
		{
			if (Op.Type != EMaskOperation::Blur && Op.Type != EMaskOperation::Levels)
			{
				EnlargeIfReduced();
			}
			else if (Op.Type == EMaskOperation::Blur && BlurResolutionDivisor > 1 && Size == FullSize)
			{
				check(Mask);
				Reduce();
			}
			switch (Op.Type)
			{
			case EMaskOperation::AOGenerator:
			{
				Mask = CreateMask(GraphBuilder, Size, TEXT("TextureSynthesis.LayerStack.Mask.Generator"));
				FMaskGeneratorParameters* Parameters = GraphBuilder.AllocParameters<FMaskGeneratorParameters>();
				Parameters->TextureSize = Size;
				Parameters->AmbientOcclusion = Inputs.AmbientOcclusion;
				Parameters->MaskOut = GraphBuilder.CreateUAV(Mask);
				const FVector2f AOWindow = GeneratorWindow(Op.AOBalance, Op.AOContrast);
				const FVector2f GlobalWindow = GeneratorWindow(Op.GlobalBalance, Op.GlobalContrast);
				Parameters->GeneratorLevels = FVector4f(AOWindow.X, AOWindow.Y, GlobalWindow.X, GlobalWindow.Y);
				Parameters->GeneratorAOInvert = Op.bAOInvert ? 1 : 0;
				Parameters->GeneratorGlobalInvert = Op.bGlobalInvert ? 1 : 0;
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Generator", *Layer.Name), ERDGPassFlags::Compute, GeneratorShader, Parameters, Groups(Size));
				break;
			}
			case EMaskOperation::Blur:
			{
				check(Mask);
				const FRDGBufferRef Next = CreateMask(GraphBuilder, Size, TEXT("TextureSynthesis.LayerStack.Mask.Blur"));
				FMaskBlurParameters* Parameters = GraphBuilder.AllocParameters<FMaskBlurParameters>();
				Parameters->TextureSize = Size;
				Parameters->MaskIn = GraphBuilder.CreateSRV(Mask);
				FIntPoint KernelSize = Op.KernelSize;
				if (Size == FullSize)
				{
					Parameters->Kernel = UploadFloats(GraphBuilder, Op.Kernel, TEXT("TextureSynthesis.LayerStack.BlurKernel"));
				}
				else
				{
					TArray<float>& Reduced = *GraphBuilder.AllocObject<TArray<float>>();
					ResampleBlurKernel(Op.Kernel, Op.KernelSize, BlurResolutionDivisor, Reduced, KernelSize);
					Parameters->Kernel = UploadFloats(GraphBuilder, Reduced, TEXT("TextureSynthesis.LayerStack.ReducedBlurKernel"));
				}
				Parameters->MaskOut = GraphBuilder.CreateUAV(Next);
				Parameters->KernelRadius = FIntPoint(KernelSize.X / 2, KernelSize.Y / 2);
				// The tiled pass gives the same bits as the direct one; it runs when the kernel fits its tile.
				if ((BlurGroupSize + KernelSize.X - 1) * (BlurGroupSize + KernelSize.Y - 1) <= BlurTileCapacity)
				{
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Blur", *Layer.Name), ERDGPassFlags::Compute, BlurTiledShader, Parameters,
						FComputeShaderUtils::GetGroupCount(Size, BlurGroupSize));
				}
				else
				{
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Blur", *Layer.Name), ERDGPassFlags::Compute, BlurShader, Parameters, Groups(Size));
				}
				Mask = Next;
				break;
			}
			case EMaskOperation::Levels:
			{
				check(Mask);
				const FRDGBufferRef Next = CreateMask(GraphBuilder, Size, TEXT("TextureSynthesis.LayerStack.Mask.Levels"));
				FMaskLevelsParameters* Parameters = GraphBuilder.AllocParameters<FMaskLevelsParameters>();
				Parameters->TextureSize = Size;
				Parameters->MaskIn = GraphBuilder.CreateSRV(Mask);
				Parameters->MaskOut = GraphBuilder.CreateUAV(Next);
				Parameters->LevelsInputMin = Op.InputMin;
				Parameters->LevelsInputMax = Op.InputMax;
				Parameters->LevelsGamma = Op.Gamma;
				Parameters->LevelsOutputMin = Op.OutputMin;
				Parameters->LevelsOutputMax = Op.OutputMax;
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Levels", *Layer.Name), ERDGPassFlags::Compute, LevelsShader, Parameters, Groups(Size));
				Mask = Next;
				break;
			}
			case EMaskOperation::SubtractStrokes:
			case EMaskOperation::NormalStrokes:
			{
				check(Mask);
				const bool bNormal = Op.Type == EMaskOperation::NormalStrokes;
				const FRDGBufferRef Next = CreateMask(GraphBuilder, Size, bNormal ? TEXT("TextureSynthesis.LayerStack.Mask.NormalStrokes") : TEXT("TextureSynthesis.LayerStack.Mask.Strokes"));
				FMaskStrokesParameters* Parameters = GraphBuilder.AllocParameters<FMaskStrokesParameters>();
				Parameters->TextureSize = Size;
				Parameters->MaskIn = GraphBuilder.CreateSRV(Mask);
				Parameters->StrokeAlpha = GraphBuilder.CreateSRV(Image(Op.Alpha, TEXT("TextureSynthesis.LayerStack.StrokeAlpha")));
				Parameters->StrokePremultiplied = GraphBuilder.CreateSRV(Image(Op.Premultiplied, TEXT("TextureSynthesis.LayerStack.StrokePremultiplied")));
				Parameters->MaskOut = GraphBuilder.CreateUAV(Next);
				if (bNormal)
				{
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.NormalStrokes", *Layer.Name), ERDGPassFlags::Compute, NormalStrokesShader, Parameters, Groups(Size));
				}
				else
				{
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.LayerStack.%s.Strokes", *Layer.Name), ERDGPassFlags::Compute, StrokesShader, Parameters, Groups(Size));
				}
				Mask = Next;
				break;
			}
			case EMaskOperation::Bitmap:
			{
				Mask = Image(Op.Bitmap, TEXT("TextureSynthesis.LayerStack.Mask.Bitmap"));
				break;
			}
			case EMaskOperation::CurvatureGenerator:
			{
				checkf(Inputs.Curvature && Settings.CurvatureKernels.IsValid(), TEXT("Layer %s uses the curvature generator without a curvature map or kernels."), *Layer.Name);
				Mask = AddCurvatureGeneratorPasses(GraphBuilder, Inputs.Curvature, Size, Op, *Settings.CurvatureKernels, Layer.Name);
				break;
			}
			}
		}
		check(Mask);
		EnlargeIfReduced();
		return Mask;
	}
}
}
