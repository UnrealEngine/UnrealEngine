// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/TextureRequest.h"

#include "Baking/GraphStepsPrivate.h"
#include "Baking/HeadLightingCachePrivate.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "GlobalShader.h"
#include "HAL/PlatformTime.h"
#include "RHIGlobals.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "Stylization/BaseStylization.h"
#include "Stylization/FNv1ReprojectionPrivate.h"
#include "Stylization/ImageResize.h"
#include "Stylization/LipColor.h"
#include "Stylization/LipColorPrivate.h"
#include "Stylization/StylizationTypesPrivate.h"
#include "TextureSynthesisShaderUtils.h"

#define TEXTURESYNTHESIS_OUTPUT_SHADER_PATH "/Plugin/TextureSynthesis/Private/Stylization/TextureOutput.usf"

namespace
{
class FOutputShaderBase : public FGlobalShader
{
public:
	FOutputShaderBase() = default;
	FOutputShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FGlobalShader(Initializer) {}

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

BEGIN_SHADER_PARAMETER_STRUCT(FOutput8BitParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Color)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutputBGRA)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisOutput8BitCS : public FOutputShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisOutput8BitCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisOutput8BitCS, FOutputShaderBase);
	using FParameters = FOutput8BitParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisOutput8BitCS, TEXTURESYNTHESIS_OUTPUT_SHADER_PATH, "Output8BitCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FOutput8BitTextureParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Color)
	SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputTexture)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisOutput8BitTextureCS : public FOutputShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisOutput8BitTextureCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisOutput8BitTextureCS, FOutputShaderBase);
	using FParameters = FOutput8BitTextureParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisOutput8BitTextureCS, TEXTURESYNTHESIS_OUTPUT_SHADER_PATH, "Output8BitTextureCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FPackOutputTextureParameters, )
	SHADER_PARAMETER(FIntPoint, Size)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, InputTexture)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutputBGRA)
END_SHADER_PARAMETER_STRUCT()

class FTextureSynthesisPackOutputTextureCS : public FOutputShaderBase
{
public:
	DECLARE_GLOBAL_SHADER(FTextureSynthesisPackOutputTextureCS);
	SHADER_USE_PARAMETER_STRUCT(FTextureSynthesisPackOutputTextureCS, FOutputShaderBase);
	using FParameters = FPackOutputTextureParameters;
};

IMPLEMENT_GLOBAL_SHADER(FTextureSynthesisPackOutputTextureCS, TEXTURESYNTHESIS_OUTPUT_SHADER_PATH, "PackOutputTextureCS", SF_Compute);

namespace UE::TextureSynthesis::Stylization
{
namespace RequestPrivate
{
using UE::TextureSynthesis::Baking::FBufferReadbackRequest;
using UE::TextureSynthesis::Baking::FGPUStepTiming;
using UE::TextureSynthesis::Baking::FPersistentBuffers;

const FName NameInput(TEXT("Input"));
const FName NameBase8Bit(TEXT("Base8Bit"));
const FName NamePrepared(TEXT("Prepared"));
const FName NameLipsApplied(TEXT("LipsApplied"));
const FName NameFNv1Albedo(TEXT("FNv1Albedo"));
const FName NameFNv1Coverage(TEXT("FNv1ExpandedCoverage"));
const FName NameColor(TEXT("Color"));
const FName NameLipCoverage(TEXT("LipCoverage"));
const FName NameLipSignedDistance(TEXT("LipSignedDistance"));
const FName NameSourceUV(TEXT("FNv1SourceUV"));
const FName NameMapCoverage(TEXT("FNv1Coverage"));

FRDGImage MakeImage(FRDGBufferRef Buffer, FIntPoint Size, EImageValues Values)
{
	FRDGImage Image;
	Image.Buffer = Buffer;
	Image.Size = Size;
	Image.Values = Values;
	return Image;
}

FRDGBufferRef AddOutput8BitPass(FRDGBuilder& GraphBuilder, FRDGBufferRef Color, FIntPoint Size)
{
	const TShaderMapRef<FTextureSynthesisOutput8BitCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	const FRDGBufferRef Output = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), Size.X * Size.Y), TEXT("TextureSynthesis.Request.OutputBGRA"));
	FOutput8BitParameters* Parameters = GraphBuilder.AllocParameters<FOutput8BitParameters>();
	Parameters->Size = Size;
	Parameters->Color = GraphBuilder.CreateSRV(Color);
	Parameters->OutputBGRA = GraphBuilder.CreateUAV(Output);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Request.Output8Bit"), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(Size));
	return Output;
}

/** The output as AddOutput8BitPass makes it, written into a texture that the caller extracts. */
FRDGTextureRef AddOutput8BitTexturePass(FRDGBuilder& GraphBuilder, FRDGBufferRef Color, FIntPoint Size)
{
	const TShaderMapRef<FTextureSynthesisOutput8BitTextureCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	// Not sRGB: a UAV cannot be. The bytes are encoded sRGB already, and a copy into an sRGB texture keeps them.
	const FRDGTextureRef Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Size, PF_B8G8R8A8, FClearValueBinding::None,
		TexCreate_ShaderResource | TexCreate_UAV), TEXT("TextureSynthesis.Request.OutputTexture"));
	FOutput8BitTextureParameters* Parameters = GraphBuilder.AllocParameters<FOutput8BitTextureParameters>();
	Parameters->Size = Size;
	Parameters->Color = GraphBuilder.CreateSRV(Color);
	Parameters->OutputTexture = GraphBuilder.CreateUAV(Output);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Request.Output8BitTexture"), ERDGPassFlags::Compute, Shader, Parameters, TexelGroupCount(Size));
	return Output;
}
}

FStylizationStaticGPUData::~FStylizationStaticGPUData()
{
	TArray<TRefCountPtr<FRDGPooledBuffer>> Buffers;
	for (TRefCountPtr<FRDGPooledBuffer>* Buffer : {&LipCoverage, &LipSignedDistance, &FNv1SourceUV, &FNv1Coverage})
	{
		if (Buffer->IsValid())
		{
			Buffers.Add(MoveTemp(*Buffer));
		}
	}
	UE::TextureSynthesis::Baking::ReleasePooledBuffersOnRenderThread(MoveTemp(Buffers));
}

bool CreateStylizationStaticGPUData(const TSharedPtr<const FLipCoverage>& Coverage, const TSharedPtr<const FFNv1SamplingMap>& Map,
	TSharedPtr<const FStylizationStaticGPUData>& OutData, FString& OutError)
{
	using namespace RequestPrivate;
	OutData.Reset();
	if (!Coverage.IsValid() || Coverage->Size.X <= 0 || Coverage->Size.Y <= 0 || Coverage->Coverage.Num() != Coverage->Size.X * Coverage->Size.Y
		|| Coverage->SignedDistance.Num() != Coverage->Coverage.Num())
	{
		OutError = TEXT("The static request data needs a loaded lip coverage.");
		return false;
	}
	if (Map.IsValid() && !IsFNv1SamplingMapComplete(*Map))
	{
		OutError = TEXT("The FNv1 sampling map is not complete.");
		return false;
	}
	const TSharedRef<FStylizationStaticGPUData> Data = MakeShared<FStylizationStaticGPUData>();
	Data->Coverage = Coverage;
	Data->Map = Map;
	FPersistentBuffers Buffers;
	if (!UE::TextureSynthesis::Baking::RunBlockingGraph([&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&)
		{
			const FLipCoverageRDG Lips = UploadLipCoverage(GraphBuilder, *Coverage);
			Buffers.Set(NameLipCoverage, Lips.Coverage.Buffer);
			Buffers.Set(NameLipSignedDistance, Lips.SignedDistance.Buffer);
			if (Map.IsValid())
			{
				const FFNv1SamplingMapRDG Uploaded = UploadFNv1SamplingMap(GraphBuilder, *Map);
				Buffers.Set(NameSourceUV, Uploaded.SourceUV);
				Buffers.Set(NameMapCoverage, Uploaded.Coverage);
			}
			Buffers.ExtractAll(GraphBuilder);
			Buffers.EndGraph();
		}, Data->UploadSeconds, OutError))
	{
		UE::TextureSynthesis::Baking::ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
		return false;
	}
	Data->LipCoverage = Buffers.GetPooled(NameLipCoverage);
	Data->LipSignedDistance = Buffers.GetPooled(NameLipSignedDistance);
	Data->FNv1SourceUV = Buffers.GetPooled(NameSourceUV);
	Data->FNv1Coverage = Buffers.GetPooled(NameMapCoverage);
	UE::TextureSynthesis::Baking::ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
	for (const TRefCountPtr<FRDGPooledBuffer>* Buffer : {&Data->LipCoverage, &Data->LipSignedDistance, &Data->FNv1SourceUV, &Data->FNv1Coverage})
	{
		Data->GPUBytes += Buffer->IsValid() ? (*Buffer)->GetSize() : 0;
	}
	OutData = Data;
	return true;
}

bool RunTextureRequestGPU(TConstArrayView<uint8> InputRGB8, const FStylizationPipelineSettings& Settings, const FStylizationStaticGPUData& Static,
	const UE::TextureSynthesis::Baking::FHeadLightingCache& Cache, const FTextureRequestLayout& Layout, const FTextureRequestOptions& Options, TArrayView<FColor> OutPixels,
	FTextureRequestResult& OutResult, FString& OutError)
{
	using namespace RequestPrivate;
	const double StartSeconds = FPlatformTime::Seconds();
	OutResult = FTextureRequestResult();
	const int32 InputSize = FBaseStylizationSettings::RequiredInputSize;
	const FIntPoint PreparedSize(PreparedImageSize, PreparedImageSize);
	const FIntPoint AtlasSize = Layout.AtlasSize;
	const int32 NumAtlasTexels = AtlasSize.X * AtlasSize.Y;
	if (InputRGB8.Num() != InputSize * InputSize * 3)
	{
		OutError = FString::Printf(TEXT("The request input must be a %d x %d RGB image of bytes."), InputSize, InputSize);
		return false;
	}
	if (Settings.bReproject != Layout.bReproject)
	{
		OutError = TEXT("The pipeline settings and the layout disagree about the reprojection.");
		return false;
	}
	if (Cache.Size != AtlasSize || !Cache.LightTerm.IsValid() || !Cache.Normals.IsValid() || !Cache.AO.IsValid())
	{
		OutError = FString::Printf(TEXT("The lighting cache was baked at %d x %d; the layout needs %d x %d."), Cache.Size.X, Cache.Size.Y, AtlasSize.X, AtlasSize.Y);
		return false;
	}
	if (Options.bOutputToTexture ? !OutPixels.IsEmpty() : OutPixels.Num() != NumAtlasTexels)
	{
		OutError = Options.bOutputToTexture ? FString(TEXT("A request whose output stays in a texture takes no pixels."))
			: FString::Printf(TEXT("The output needs %d pixels."), NumAtlasTexels);
		return false;
	}
	if (Options.bOutputToTexture && !CanOutputRequestToTexture())
	{
		OutError = TEXT("The RHI cannot write the output into a texture (no typed UAV stores of PF_B8G8R8A8).");
		return false;
	}
	if (Layout.bReproject)
	{
		if (!Static.Map.IsValid() || Static.Map->Size != AtlasSize || !Static.FNv1SourceUV.IsValid() || !Static.FNv1Coverage.IsValid())
		{
			OutError = TEXT("The reprojection needs the FNv1 sampling map of the atlas size in the static data.");
			return false;
		}
	}
	else if (AtlasSize != PreparedSize)
	{
		OutError = FString::Printf(TEXT("Without reprojection the atlas is the lips-applied image of %d x %d."), PreparedImageSize, PreparedImageSize);
		return false;
	}
	if (!ValidateStylizationSettings(Settings, Static.Coverage.Get(), Layout.bReproject ? Static.Map.Get() : nullptr, OutError))
	{
		return false;
	}
	if (Settings.bApplyLips && (!Static.LipCoverage.IsValid() || !Static.LipSignedDistance.IsValid()))
	{
		OutError = TEXT("The lip stage needs the lip coverage in the static data.");
		return false;
	}
	if (!UE::TextureSynthesis::Baking::CanRunComputeGraphs(OutError))
	{
		return false;
	}

	// The input bytes as float4 byte values (EImageValues::Bytes), xyz used.
	const double StepStart = FPlatformTime::Seconds();
	TArray<FVector4f> Input;
	Input.SetNumUninitialized(InputSize * InputSize);
	for (int32 Index = 0; Index < Input.Num(); ++Index)
	{
		Input[Index] = FVector4f(InputRGB8[Index * 3], InputRGB8[Index * 3 + 1], InputRGB8[Index * 3 + 2], 0.0f);
	}
	TArray<FGPUStepTiming>& Steps = OutResult.Steps;
	Steps.Add({TEXT("Input packing on the CPU"), FPlatformTime::Seconds() - StepStart, 0.0, false});
	Steps.Add({TEXT("Lighting cache of the head: AO, normals, curvature, masks, light term"), 0.0, 0.0, true});
	Steps.Add({TEXT("Static data: lip coverage and sampling map"), 0.0, 0.0, true});

	FPersistentBuffers Buffers;
	const FIntPoint InputDimensions(InputSize, InputSize);
	const FBaseStylizationSettings& Base = Settings.Base;

	// The step groups, in the order of the app's pipeline: base stylization, enlargement, lips, reprojection, then the lighting.
	const auto AddInput = [&](FRDGBuilder& GraphBuilder)
	{
		Buffers.Set(NameInput, CreateStructuredBuffer(GraphBuilder, TEXT("TextureSynthesis.Request.Input"), sizeof(FVector4f), Input.Num(), Input.GetData(), Input.Num() * sizeof(FVector4f),
			ERDGInitialDataFlags::NoCopy));
	};
	const auto AddBase = [&](FRDGBuilder& GraphBuilder)
	{
		// Base stylization, with the app's zero-strength bypass.
		const FRDGImage InputBytes = MakeImage(Buffers.Get(GraphBuilder, NameInput), InputDimensions, EImageValues::Bytes);
		Buffers.Set(NameBase8Bit, AddBaseStylizationStages(GraphBuilder, Base, InputBytes).Buffer);
	};
	const auto AddEnlarge = [&](FRDGBuilder& GraphBuilder)
	{
		const FRDGImage Base8Bit = MakeImage(Buffers.Get(GraphBuilder, NameBase8Bit), InputDimensions, EImageValues::Bytes);
		Buffers.Set(NamePrepared, AddCubicResizePasses(GraphBuilder, Base8Bit, PreparedSize, TEXT("TextureSynthesis.Pipeline.Prepared")).Buffer);
	};
	const auto AddLips = [&](FRDGBuilder& GraphBuilder)
	{
		const FRDGImage Prepared = MakeImage(Buffers.Get(GraphBuilder, NamePrepared), PreparedSize, EImageValues::Bytes);
		if (!Settings.bApplyLips)
		{
			Buffers.Set(NameLipsApplied, Prepared.Buffer);
			return;
		}
		FLipCoverageRDG Lips;
		Lips.Size = Static.Coverage->Size;
		Lips.Coverage.Buffer = GraphBuilder.RegisterExternalBuffer(Static.LipCoverage);
		Lips.Coverage.Size = Lips.Size;
		Lips.SignedDistance.Buffer = GraphBuilder.RegisterExternalBuffer(Static.LipSignedDistance);
		Lips.SignedDistance.Size = Lips.Size;
		const FRDGImage Feather = AddLipFeatherPass(GraphBuilder, Lips, Settings.Lips.Feather);
		Buffers.Set(NameLipsApplied, AddLipComposePass(GraphBuilder, Prepared, Feather, Settings.Lips).Buffer);
	};
	const auto AddReprojection = [&](FRDGBuilder& GraphBuilder)
	{
		FFNv1SamplingMapRDG Map;
		Map.Size = AtlasSize;
		Map.SourceUV = GraphBuilder.RegisterExternalBuffer(Static.FNv1SourceUV);
		Map.Coverage = GraphBuilder.RegisterExternalBuffer(Static.FNv1Coverage);
		const FFNv1ReprojectionResult Reprojected = AddFNv1ReprojectionPasses(GraphBuilder, MakeImage(Buffers.Get(GraphBuilder, NameLipsApplied), PreparedSize, EImageValues::Bytes), Map);
		Buffers.Set(NameFNv1Albedo, Reprojected.Albedo.Buffer);
		Buffers.Set(NameFNv1Coverage, Reprojected.ExpandedCoverage.Buffer);
	};
	const auto AddCompose = [&](FRDGBuilder& GraphBuilder)
	{
		// The stack reads the albedo as unit display values.
		const FRDGImage Albedo = MakeImage(Buffers.Get(GraphBuilder, Layout.bReproject ? NameFNv1Albedo : NameLipsApplied), AtlasSize, EImageValues::Bytes);
		const FRDGImage AlbedoUnit = AddBytesToUnitPass(GraphBuilder, Albedo, TEXT("TextureSynthesis.Chain.AlbedoUnit"));
		Buffers.Set(NameColor, UE::TextureSynthesis::Baking::AddHeadLightingComposePasses(GraphBuilder, Cache, GraphBuilder.CreateSRV(AlbedoUnit.Buffer)));
	};

	const auto AddOutput = [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
	{
		const FRDGBufferRef Color = Buffers.Get(GraphBuilder, NameColor);
		if (Options.bOutputToTexture)
		{
			GraphBuilder.QueueTextureExtraction(AddOutput8BitTexturePass(GraphBuilder, Color, AtlasSize), &OutResult.OutputTexture, ERHIAccess::SRVMask);
			return;
		}
		const FRDGBufferRef Output = AddOutput8BitPass(GraphBuilder, Color, AtlasSize);
		Readbacks.Add({Output, OutPixels.GetData(), static_cast<uint32>(NumAtlasTexels * sizeof(FColor))});
	};

	double GraphSeconds = 0.0;
	const auto RunGraph = [&](const TCHAR* StepName, bool bExtract, TFunctionRef<void(FRDGBuilder&, TArray<FBufferReadbackRequest>&)> Build)
	{
		const bool bOK = UE::TextureSynthesis::Baking::RunBlockingGraph([&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
		{
			Build(GraphBuilder, Readbacks);
			if (bExtract)
			{
				Buffers.ExtractAll(GraphBuilder);
			}
			Buffers.EndGraph();
		}, GraphSeconds, OutError);
		Steps.Add({StepName, 0.0, GraphSeconds, false});
		return bOK;
	};

	bool bOK = true;
	if (Options.bPerStepDiagnostics)
	{
		bOK = RunGraph(TEXT("Input upload"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddInput(GraphBuilder); })
			&& RunGraph(TEXT("Base stylization"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddBase(GraphBuilder); })
			&& RunGraph(TEXT("Enlargement to 1024"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddEnlarge(GraphBuilder); })
			&& RunGraph(TEXT("Lips"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddLips(GraphBuilder); })
			&& (!Layout.bReproject || RunGraph(TEXT("FNv1 reprojection"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddReprojection(GraphBuilder); }))
			&& RunGraph(TEXT("Compose with the cached lighting"), true, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>&) { AddCompose(GraphBuilder); })
			&& RunGraph(Options.bOutputToTexture ? TEXT("8-bit output into a texture") : TEXT("8-bit output and readback"), false, [&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks) { AddOutput(GraphBuilder, Readbacks); });
		// The intermediate images of the step groups are released; the output is already on the CPU.
		UE::TextureSynthesis::Baking::ReleasePooledBuffersOnRenderThread(Buffers.TakeAllPooled());
	}
	else
	{
		bOK = RunGraph(Options.bOutputToTexture ? TEXT("One graph: input upload, base stylization, enlargement, lips, reprojection, compose, 8-bit output into a texture")
			: TEXT("One graph: input upload, base stylization, enlargement, lips, reprojection, compose, 8-bit output, readback"), false,
			[&](FRDGBuilder& GraphBuilder, TArray<FBufferReadbackRequest>& Readbacks)
			{
				AddInput(GraphBuilder);
				AddBase(GraphBuilder);
				AddEnlarge(GraphBuilder);
				AddLips(GraphBuilder);
				if (Layout.bReproject)
				{
					AddReprojection(GraphBuilder);
				}
				AddCompose(GraphBuilder);
				AddOutput(GraphBuilder, Readbacks);
			});
	}
	if (!bOK)
	{
		if (OutResult.OutputTexture.IsValid())
		{
			UE::TextureSynthesis::Baking::ReleasePooledTextureOnRenderThread(MoveTemp(OutResult.OutputTexture));
		}
		return false;
	}

	OutResult.RHIName = GDynamicRHI ? GDynamicRHI->GetName() : TEXT("");
	OutResult.AdapterName = GRHIGlobals.GpuInfo.AdapterName;
	OutResult.TotalSeconds = FPlatformTime::Seconds() - StartSeconds;
	return true;
}

bool CanOutputRequestToTexture()
{
	return RHIIsTypedUAVStoreSupported(PF_B8G8R8A8);
}

bool ReadBackRequestOutputTexture(const TRefCountPtr<IPooledRenderTarget>& Texture, TArrayView<FColor> OutPixels, double& OutSeconds, FString& OutError)
{
	OutSeconds = 0.0;
	if (!Texture.IsValid())
	{
		OutError = TEXT("There is no texture to read back.");
		return false;
	}
	const FPooledRenderTargetDesc& Desc = Texture->GetDesc();
	const FIntPoint Size = Desc.Extent;
	if (Desc.Format != PF_B8G8R8A8 || OutPixels.Num() != Size.X * Size.Y)
	{
		OutError = FString::Printf(TEXT("The readback of a %d x %d %s texture needs a PF_B8G8R8A8 texture and %d pixels, not %d."), Size.X, Size.Y,
			GetPixelFormatString(Desc.Format), Size.X * Size.Y, OutPixels.Num());
		return false;
	}
	// A pass packs the texels into a buffer, so that the readback is the request's own buffer readback, without row pitches.
	return UE::TextureSynthesis::Baking::RunBlockingGraph([&](FRDGBuilder& GraphBuilder, TArray<UE::TextureSynthesis::Baking::FBufferReadbackRequest>& Readbacks)
	{
		const TShaderMapRef<FTextureSynthesisPackOutputTextureCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		const FRDGBufferRef Packed = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), Size.X * Size.Y), TEXT("TextureSynthesis.Readback.OutputBGRA"));
		FPackOutputTextureParameters* Parameters = GraphBuilder.AllocParameters<FPackOutputTextureParameters>();
		Parameters->Size = Size;
		Parameters->InputTexture = GraphBuilder.RegisterExternalTexture(Texture);
		Parameters->OutputBGRA = GraphBuilder.CreateUAV(Packed);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TextureSynthesis.Readback.PackOutputTexture"), ERDGPassFlags::Compute, Shader, Parameters,
			TexelGroupCount(Size));
		Readbacks.Add({Packed, OutPixels.GetData(), static_cast<uint32>(OutPixels.Num() * sizeof(FColor))});
	}, OutSeconds, OutError);
}
}
