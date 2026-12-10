// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Functionality for a real time illuminance meter reference for the sky light and sun.
=============================================================================*/

#include "IlluminanceMeterVisualization.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ScenePrivate.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "DataDrivenShaderPlatformInfo.h"
#include "PixelShaderUtils.h"
#include "PostProcess/DisplayComposite.h"
#include "ReflectionEnvironmentCapture.h"
#include "RenderBroker.h"
#include "RenderGraphUtils.h"
#include "RHIResources.h"
#include "RHIShaderPlatform.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "SceneRendering.h"
#include "ShaderCompiler.h"
#include "ShaderPrint.h"
#include "ShaderPrintParameters.h"
#include "SystemTextures.h"

#define LOCTEXT_NAMESPACE "IlluminanceMeterVisualization"

DECLARE_GPU_STAT(IlluminanceMeter);

static bool CanIlluminanceMeterDisplayOnPlatform(EShaderPlatform Platform)
{
	return GetMaxSupportedFeatureLevel(Platform) >= ERHIFeatureLevel::ES3_1;
}

static bool ShouldCompileIlluminanceMeterShaders(EShaderPlatform Platform)
{
	// On some consoles, the ALU heavy print shader (compiled without optimizations for the sake of low compilation time) would spill
	// registers. Debug view mode shaders are only cooked for consoles with r.ForceDebugViewModes.
	return CanIlluminanceMeterDisplayOnPlatform(Platform) && AllowDebugViewmodes(Platform);
}

class FCopyCubemapToIlluminanceMeterCubemapPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FCopyCubemapToIlluminanceMeterCubemapPS);
	SHADER_USE_PARAMETER_STRUCT(FCopyCubemapToIlluminanceMeterCubemapPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, SourceCubemapTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceCubemapSampler)
		SHADER_PARAMETER(FVector2f, SvPositionToUVScale)
		SHADER_PARAMETER(int32, CubeFace)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileIlluminanceMeterShaders(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FCopyCubemapToIlluminanceMeterCubemapPS, "/Engine/Private/ReflectionEnvironmentShaders.usf", "CopyCubemapToIlluminanceMeterCubemapPS", SF_Pixel);

class FDownsampleIntegrateCubemapIlluminancePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDownsampleIntegrateCubemapIlluminancePS);
	SHADER_USE_PARAMETER_STRUCT(FDownsampleIntegrateCubemapIlluminancePS, FGlobalShader);
	
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE_SRV(TextureCube, SourceCubemapTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceCubemapSampler)
		SHADER_PARAMETER(FVector2f, SvPositionToUVScale)
		SHADER_PARAMETER(int32, CubeFace)
		SHADER_PARAMETER(int32, MipIndex)
		SHADER_PARAMETER(int32, NumMips)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileIlluminanceMeterShaders(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FDownsampleIntegrateCubemapIlluminancePS, "/Engine/Private/ReflectionEnvironmentShaders.usf", "DownsampleIntegrateCubemapIlluminancePS", SF_Pixel);

/** The illuminance meter's shaders that compute and display its results. */
class FIlluminanceMeterShader : public FGlobalShader
{
public:
	FIlluminanceMeterShader() = default;
	FIlluminanceMeterShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileIlluminanceMeterShaders(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("VISUALIZE_ILLUMINANCE_METER"), 1);
	}
};

class FIntegrateIlluminanceMeterCS : public FIlluminanceMeterShader
{
	DECLARE_GLOBAL_SHADER(FIntegrateIlluminanceMeterCS);
	SHADER_USE_PARAMETER_STRUCT(FIntegrateIlluminanceMeterCS, FIlluminanceMeterShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, SourceCubemapTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceCubemapSampler)
		SHADER_PARAMETER(int32, CubeMipIndexToSampleIlluminance)
		SHADER_PARAMETER(FVector3f, SkyLightCaptureWorlPos)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float4>, RWIlluminance)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FIntegrateIlluminanceMeterCS, "/Engine/Private/ReflectionEnvironmentShaders.usf", "IntegrateIlluminanceMeterCS", SF_Compute);

class FIlluminanceMeterProjectCubemapPS : public FIlluminanceMeterShader
{
	DECLARE_GLOBAL_SHADER(FIlluminanceMeterProjectCubemapPS);
	SHADER_USE_PARAMETER_STRUCT(FIlluminanceMeterProjectCubemapPS, FIlluminanceMeterShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, SourceCubemapTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceCubemapSampler)
		SHADER_PARAMETER(FVector2f, SvPositionToUVScale)
		SHADER_PARAMETER(uint32, bSphere)
		SHADER_PARAMETER(uint32, bIntegratedCube)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FIlluminanceMeterProjectCubemapPS, "/Engine/Private/ReflectionEnvironmentShaders.usf", "IlluminanceMeterProjectCubemapPS", SF_Pixel);

class FPrintIlluminanceMeterCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FPrintIlluminanceMeterCS);
	SHADER_USE_PARAMETER_STRUCT(FPrintIlluminanceMeterCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, Illuminance)
		SHADER_PARAMETER(int32, CurrentCubemapResolution)
		SHADER_PARAMETER(int32, SkyLightCubemapMaxResolution)
		SHADER_PARAMETER(int32, HardwareCubemapMaxResolution)
		SHADER_PARAMETER(FUintVector2, IlluminanceMapLabelPosition)
		SHADER_PARAMETER(FUintVector2, SkyLightMapLabelPosition)
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintParameters)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return FIlluminanceMeterShader::ShouldCompilePermutation(Parameters) && ShaderPrint::IsSupported(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		// Stay debug and skip optimizations to reduce compilation time on this long shader.
		OutEnvironment.CompilerFlags.Add(CFLAG_Debug);
		OutEnvironment.SetDefine(TEXT("PRINT_ILLUMINANCE_METER"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FPrintIlluminanceMeterCS, "/Engine/Private/ReflectionEnvironmentShaders.usf", "PrintIlluminanceMeterCS", SF_Compute);

namespace UE::Renderer::IlluminanceMeter
{
	namespace
	{
		const FIntPoint MapSize(500, 250);
		const FIntPoint SphereSize(250, 250);

		FRDGTextureRef GetSkyLightCubemap(FRDGBuilder& GraphBuilder, const FReflectionEnvironmentSceneExtension& ReflectionExtension)
		{
			FRHITexture* Texture = ReflectionExtension.GetSkyLightCubemapRHI();
			if (!Texture)
			{
				Texture = GBlackTextureCube->TextureRHI;
			}

			return RegisterExternalTexture(GraphBuilder, Texture, TEXT("SkyLightCubemap"));
		}

		/** Returns a cubemap of the illuminance contribution of each texel of the sky light cubemap, summed up in the mips. */
		FRDGTextureRef AddIlluminanceCubemapPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef SkyLightCubemap)
		{
			const int32 CubemapSize = SkyLightCubemap->Desc.Extent.X;
			const int32 NumReflectionCaptureMips = GetNumMips(CubemapSize);
			const FRDGTextureDesc TextureDesc = FRDGTextureDesc::CreateCube(CubemapSize, PF_A32B32G32R32F, FClearValueBinding::Black, 
				TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_TargetArraySlicesIndependently | TexCreate_DisableDCC, NumReflectionCaptureMips);
			FRDGTextureRef IlluminanceMeterCubeTexture = GraphBuilder.CreateTexture(TextureDesc, TEXT("IlluminanceMeterTexture"));

			// 1- Compute illuminance contribution for each texel luminance as a function of their solid angle in the source cube map
			{
				RDG_EVENT_SCOPE(GraphBuilder, "CopyCubemapToIlluminanceMeterCubemap");

				TShaderMapRef<FCopyCubemapToIlluminanceMeterCubemapPS> PixelShader(View.ShaderMap);

				for (uint32 CubeFace = 0; CubeFace < CubeFace_MAX; CubeFace++)
				{
					auto* PassParameters = GraphBuilder.AllocParameters<FCopyCubemapToIlluminanceMeterCubemapPS::FParameters>();
					PassParameters->ViewUniformBuffer = View.ViewUniformBuffer;
					PassParameters->SourceCubemapSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
					PassParameters->SourceCubemapTexture = SkyLightCubemap;
					PassParameters->CubeFace = CubeFace;
					PassParameters->SvPositionToUVScale = FVector2f(1.0f / CubemapSize, 1.0f / CubemapSize);
					PassParameters->RenderTargets[0] = FRenderTargetBinding(IlluminanceMeterCubeTexture, ERenderTargetLoadAction::ENoAction, 0, CubeFace);

					const FIntRect ViewRect(0, 0, CubemapSize, CubemapSize);

					FPixelShaderUtils::AddFullscreenPass(
						GraphBuilder,
						View.ShaderMap,
						RDG_EVENT_NAME("FCopyCubemapToIlluminanceMeterCubemap"),
						PixelShader,
						PassParameters,
						ViewRect);
				}
			}

			// 2- Generate all the mips of the cubemap, each time storing the sum the contributions to illuminance.
			{
				RDG_EVENT_SCOPE(GraphBuilder, "IntegrateCubemapIlluminance");

				TShaderMapRef<FDownsampleIntegrateCubemapIlluminancePS> PixelShader(View.ShaderMap);
				const int32 NumMips = IlluminanceMeterCubeTexture->Desc.NumMips;

				for (int32 MipIndex = 1; MipIndex < NumMips; MipIndex++)
				{
					const int32 MipSize = 1 << (NumMips - MipIndex - 1);
					const FIntRect ViewRect(0, 0, MipSize, MipSize);

					for (int32 CubeFace = 0; CubeFace < CubeFace_MAX; CubeFace++)
					{
						auto* PassParameters = GraphBuilder.AllocParameters<FDownsampleIntegrateCubemapIlluminancePS::FParameters>();
						PassParameters->SourceCubemapTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(IlluminanceMeterCubeTexture, MipIndex - 1));
						PassParameters->SourceCubemapSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
						PassParameters->CubeFace = CubeFace;
						PassParameters->MipIndex = MipIndex;
						PassParameters->NumMips = NumMips;
						PassParameters->SvPositionToUVScale = FVector2f(1.0f / MipSize, 1.0f / MipSize);
						PassParameters->RenderTargets[0] = FRenderTargetBinding(IlluminanceMeterCubeTexture, ERenderTargetLoadAction::ENoAction, MipIndex, CubeFace);

						FPixelShaderUtils::AddFullscreenPass(
							GraphBuilder,
							View.ShaderMap,
							RDG_EVENT_NAME("CreateCubeMips (Mip: %d, Face: %d)", MipIndex, CubeFace),
							PixelShader,
							PassParameters,
							ViewRect);
					}
				}
			}

			return IlluminanceMeterCubeTexture;
		}

		// 3- Sum up each faces
		FRDGBufferRef AddIntegratePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef IlluminanceCubemap, const FVector& CapturePosition)
		{
			FRDGBufferRef Illuminance = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(FVector4f), 2), TEXT("IlluminanceMeter.Illuminance"));

			FIntegrateIlluminanceMeterCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FIntegrateIlluminanceMeterCS::FParameters>();
			PassParameters->ViewUniformBuffer = View.ViewUniformBuffer;
			PassParameters->SourceCubemapTexture = IlluminanceCubemap;
			PassParameters->SourceCubemapSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			PassParameters->CubeMipIndexToSampleIlluminance = IlluminanceCubemap->Desc.NumMips - 1;
			PassParameters->SkyLightCaptureWorlPos = FVector3f(CapturePosition);
			PassParameters->RWIlluminance = GraphBuilder.CreateUAV(Illuminance, PF_A32B32G32R32F);

			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Integrate"), View.ShaderMap->GetShader<FIntegrateIlluminanceMeterCS>(), PassParameters, FIntVector(1, 1, 1));
			return Illuminance;
		}

		FRDGTextureRef AddProjectCubemapPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef Cubemap, FIntPoint Size, bool bSphere, bool bIntegratedCube, const TCHAR* Name)
		{
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Size, PF_FloatRGBA, FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, Name);

			FIlluminanceMeterProjectCubemapPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FIlluminanceMeterProjectCubemapPS::FParameters>();
			PassParameters->ViewUniformBuffer = View.ViewUniformBuffer;
			PassParameters->SourceCubemapTexture = Cubemap;
			PassParameters->SourceCubemapSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			PassParameters->SvPositionToUVScale = FVector2f(1.0f / Size.X, 1.0f / Size.Y);
			PassParameters->bSphere = bSphere;
			PassParameters->bIntegratedCube = bIntegratedCube;
			PassParameters->RenderTargets[0] = FRenderTargetBinding(Texture, ERenderTargetLoadAction::ENoAction);

			TShaderMapRef<FIlluminanceMeterProjectCubemapPS> PixelShader(View.ShaderMap);
			FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("%s", Name), PixelShader, PassParameters, FIntRect(FIntPoint::ZeroValue, Size));
			return Texture;
		}

		void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FScene& Scene, const FViewInfo& View)
		{
			using namespace UE::Renderer::Requests;
			static const FText Description = INVTEXT(
				"The illuminance from the sky light and the sun at the sky light capture position.\n"
				"The sky light is its real time capture when available, otherwise its processed cubemap, scaled by the sky light color.\n"
				"Illuminance: a buffer of two RGBA32F elements, in lux, alpha 0:\n"
				" [0].rgb: sky light illuminance on an upward facing (+Z) surface\n"
				" [1].rgb: illuminance of the first atmosphere light at normal incidence (no cosine of its elevation),\n"
				"  attenuated by the atmosphere transmittance and planet shadow when the scene has a sky atmosphere\n"
				"The two are not measured on the same surface, so their sum is not the illuminance of any one surface.\n"
				"IlluminanceMap: RGBA16F 500x250 lat-long map of the sky light radiance times NoL for the +Z normal, which [0] integrates.\n"
				"SkyLightMap: RGBA16F 500x250 lat-long map of the sky light radiance.\n"
				" The maps span azimuth 0-360 degrees along x, and +Z to -Z along y.\n"
				"IlluminanceSphere, SkyLightSphere: RGBA16F 250x250, the same as spheres seen with the view's rotation, black outside the sphere.\n"
				"The maps and spheres are pre-exposed like scene color, with alpha 1.\n"
				"Data: the cubemap resolution and capture position.");

			FBroker& Broker = FBroker::Get(View);
			const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, { .EndpointName = SkyLightEndpoint, .PrimaryOutput = IlluminanceMapOutput, .Description = Description });
			if (Requests.IsEmpty())
			{
				return;
			}

			const FReflectionEnvironmentSceneExtension& ReflectionExtension = Scene.GetExtension<FReflectionEnvironmentSceneExtension>();
			const FSkyLightSceneProxy* SkyLight = ReflectionExtension.GetSkyLight();
			if (!SkyLight || View.bIsSceneCapture || View.bIsReflectionCapture || View.bIsPlanarReflection || !CanIlluminanceMeterDisplayOnPlatform(View.GetShaderPlatform()))
			{
				for (const FRequest* Request : Requests)
				{
					Broker.Fail(*Request, EResultCode::Unavailable, LOCTEXT("NoSkyLight", "The illuminance meter needs a sky light, and a view that isn't a capture."));
				}
				return;
			}

			if (!AllowDebugViewmodes(View.GetShaderPlatform()))
			{
				for (const FRequest* Request : Requests)
				{
					Broker.Fail(*Request, EResultCode::Unavailable, LOCTEXT("NoDebugViewModeShaders", "The debug view mode shaders aren't available, see r.ForceDebugViewModes."));
				}
				return;
			}

			RDG_EVENT_SCOPE_STAT(GraphBuilder, IlluminanceMeter, "IlluminanceMeter");

			FRDGTextureRef SkyLightCubemap = GetSkyLightCubemap(GraphBuilder, ReflectionExtension);
			FRDGTextureRef IlluminanceCubemap = AddIlluminanceCubemapPasses(GraphBuilder, View, SkyLightCubemap);
			FRDGBufferRef Illuminance = AddIntegratePass(GraphBuilder, View, IlluminanceCubemap, SkyLight->CapturePosition);

			const FScreenPassTexture IlluminanceMap(AddProjectCubemapPass(GraphBuilder, View, IlluminanceCubemap, MapSize, false, true, TEXT("IlluminanceMeter.IlluminanceMap")));
			const FScreenPassTexture IlluminanceSphere(AddProjectCubemapPass(GraphBuilder, View, IlluminanceCubemap, SphereSize, true, true, TEXT("IlluminanceMeter.IlluminanceSphere")));
			const FScreenPassTexture SkyLightMap(AddProjectCubemapPass(GraphBuilder, View, SkyLightCubemap, MapSize, false, false, TEXT("IlluminanceMeter.SkyLightMap")));
			const FScreenPassTexture SkyLightSphere(AddProjectCubemapPass(GraphBuilder, View, SkyLightCubemap, SphereSize, true, false, TEXT("IlluminanceMeter.SkyLightSphere")));

			FIlluminanceMeterResponseData Data;
			Data.CubemapResolution = SkyLightCubemap->Desc.Extent.X;
			Data.HardwareCubemapMaxResolution = GetMaxCubeTextureDimension();
			static auto* SkyLightCubemapMaxResolutionCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyLight.CubemapMaxResolution"));
			Data.SkyLightCubemapMaxResolution = SkyLightCubemapMaxResolutionCVar ? SkyLightCubemapMaxResolutionCVar->GetInt() : 0;
			Data.CapturePosition = SkyLight->CapturePosition;

			for (const FRequest* Request : Requests)
			{
				FResponseBuilder Response;
				Response.Buffers.Add({ .Name = IlluminanceOutput, .Buffer = Illuminance, .Flags = EResourceExportFlags::None });
				Response.Textures.Add({ .Name = IlluminanceMapOutput, .Texture = IlluminanceMap, .Flags = EResourceExportFlags::None });
				Response.Textures.Add({ .Name = IlluminanceSphereOutput, .Texture = IlluminanceSphere, .Flags = EResourceExportFlags::None });
				Response.Textures.Add({ .Name = SkyLightMapOutput, .Texture = SkyLightMap, .Flags = EResourceExportFlags::None });
				Response.Textures.Add({ .Name = SkyLightSphereOutput, .Texture = SkyLightSphere, .Flags = EResourceExportFlags::None });
				Response.Data = FInstancedStruct::Make(Data);
				Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
			}
		}
	}

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FSceneRenderer& SceneRenderer)
	{
		if (!SceneRenderer.Scene || !CanIlluminanceMeterDisplayOnPlatform(SceneRenderer.Scene->GetShaderPlatform()))
		{
			return;
		}

		for (const FViewInfo& View : SceneRenderer.Views)
		{
			RDG_GPU_MASK_SCOPE(GraphBuilder, View.GPUMask);
			RespondToEndpointRequests(GraphBuilder, *SceneRenderer.Scene, View);
		}
	}
}

namespace UE::Renderer::IlluminanceMeter::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		const FIntPoint IlluminanceMapOrigin(100, 110);
		const FIntPoint SkyLightMapOrigin(100, 370);
		const FIntPoint SphereOffset(MapSize.X + 10, 0);

		/** Where the label of a sphere is printed: to its right. */
		FUintVector2 GetSphereLabelPosition(FIntPoint MapOrigin)
		{
			const FIntPoint Position = MapOrigin + SphereOffset + FIntPoint(SphereSize.X + 10, SphereSize.Y / 2);
			return FUintVector2(Position.X, Position.Y);
		}

		void AddPreviewCompositePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Preview, FIntPoint Origin,
			const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding)
		{
			if (!Preview.IsValid())
			{
				return;
			}

			FScreenPassRenderTarget PreviewOutput = Output;
			PreviewOutput.ViewRect.Min = Output.ViewRect.Min + Origin;
			PreviewOutput.ViewRect.Max = PreviewOutput.ViewRect.Min + Preview.ViewRect.Size();
			PreviewOutput.ViewRect.Clip(Output.ViewRect);
			PreviewOutput.LoadAction = ERenderTargetLoadAction::ELoad;
			if (PreviewOutput.ViewRect.IsEmpty())
			{
				return;
			}

			AddDisplayCompositePass(GraphBuilder, View, Preview, PreviewOutput, OutputEncoding, EDisplayCompositeFlags::Opaque | EDisplayCompositeFlags::SRGB);
		}

		void AddPrintPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGBufferRef Illuminance, const FIlluminanceMeterResponseData& Data, const FScreenPassRenderTarget& Output)
		{
			if (!ShaderPrint::IsSupported(View.GetShaderPlatform()))
			{
				return;
			}

			static const FLazyName ContextName(TEXT("IlluminanceMeter"));

			ShaderPrint::RequestSpaceForCharacters(1024);

			const FShaderPrintData& ShaderPrintData = ShaderPrint::GetOrCreateShaderPrintData(GraphBuilder, View, ContextName);
			if (!ShaderPrint::IsEnabled(ShaderPrintData))
			{
				return;
			}

			FPrintIlluminanceMeterCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FPrintIlluminanceMeterCS::FParameters>();
			PassParameters->Illuminance = GraphBuilder.CreateSRV(Illuminance, PF_A32B32G32R32F);
			PassParameters->CurrentCubemapResolution = Data.CubemapResolution;
			PassParameters->SkyLightCubemapMaxResolution = Data.SkyLightCubemapMaxResolution;
			PassParameters->HardwareCubemapMaxResolution = Data.HardwareCubemapMaxResolution;
			PassParameters->IlluminanceMapLabelPosition = GetSphereLabelPosition(IlluminanceMapOrigin);
			PassParameters->SkyLightMapLabelPosition = GetSphereLabelPosition(SkyLightMapOrigin);
			ShaderPrint::SetParameters(GraphBuilder, ShaderPrintData, PassParameters->ShaderPrintParameters);

			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Print"), View.ShaderMap->GetShader<FPrintIlluminanceMeterCS>(), PassParameters, FIntVector(1, 1, 1));

			// The text is screen space: a depth texture is only needed to bind.
			ShaderPrint::DrawView(GraphBuilder, View, ContextName, Output, FScreenPassTexture(GSystemTextures.GetDepthDummy(GraphBuilder)));
		}

		class FIlluminanceMeterViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				if (!Renderer.ViewFamily.EngineShowFlags.As<FVisualizeShowFlags>().VisualizeSkyLightIlluminance || !AllowDebugViewmodes(Renderer.ShaderPlatform))
				{
					return false;
				}

				SkyLightRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					SkyLightRequests[ViewIndex] = AddViewRequest(Renderer, ViewIndex, SkyLightEndpoint);
				}
				return true;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				if (!SkyLightRequests.IsValidIndex(ViewIndex))
				{
					return;
				}

				const Requests::FPendingResponse* Response = GetResponse(Renderer, SkyLightRequests[ViewIndex]);
				const FIlluminanceMeterResponseData* Data = Response ? Response->Data.GetPtr<FIlluminanceMeterResponseData>() : nullptr;
				if (!Data)
				{
					return;
				}

				RDG_EVENT_SCOPE(GraphBuilder, "IlluminanceMeterVisualization");

				const FViewInfo& View = Renderer.Views[ViewIndex];
				AddPreviewCompositePass(GraphBuilder, View, GetTexture(Response, IlluminanceMapOutput), IlluminanceMapOrigin, Output, OutputEncoding);
				AddPreviewCompositePass(GraphBuilder, View, GetTexture(Response, IlluminanceSphereOutput), IlluminanceMapOrigin + SphereOffset, Output, OutputEncoding);
				AddPreviewCompositePass(GraphBuilder, View, GetTexture(Response, SkyLightMapOutput), SkyLightMapOrigin, Output, OutputEncoding);
				AddPreviewCompositePass(GraphBuilder, View, GetTexture(Response, SkyLightSphereOutput), SkyLightMapOrigin + SphereOffset, Output, OutputEncoding);

				if (!Response->Buffers.IsEmpty())
				{
					AddPrintPass(GraphBuilder, View, Response->Buffers[0].Buffer, *Data, Output);
				}
			}

		private:
			/** Per view. */
			TArray<TSharedPtr<const Requests::FRequest>, TInlineAllocator<1>> SkyLightRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FIlluminanceMeterViewModeCompositor>();
	}
}

#undef LOCTEXT_NAMESPACE

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::IlluminanceMeter::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION
