// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindDebugView.h"

#include "DynamicWindProvider.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "ScreenPass.h"
#include "SceneView.h"
#include "SceneInterface.h"
#include "ScenePrivate.h"
#include "PostProcess/PostProcessing.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "PipelineStateCache.h"
#include "CommonRenderResources.h"

#if UE_ENABLE_DEBUG_DRAWING

namespace DynamicWindDebug
{
	// ── Force-field arrows ─ DynamicWind.Debug.Arrow.* ───────────────────────────────────────────
	static TAutoConsoleVariable<bool> CVarArrowEnable(
		TEXT("DynamicWind.Debug.Arrow.Enable"), false,
		TEXT("Draw a world-space arrow at each grid node inside the force volumes, along the summed radial force field."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarArrowCellSize(
		TEXT("DynamicWind.Debug.Arrow.CellSize"), 200.0f,
		TEXT("World-space spacing (cm) between arrow grid nodes. Default 200 (2 metres)."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarArrowScale(
		TEXT("DynamicWind.Debug.Arrow.Scale"), 80.0f,
		TEXT("World-space length (cm) of a full-magnitude force arrow; length scales with field magnitude over 0..MaxForce."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarArrowMaxForce(
		TEXT("DynamicWind.Debug.Arrow.MaxForce"), 100.0f,
		TEXT("Force-field magnitude mapped to full arrow length and the top of the turbo colour gradient."),
		ECVF_RenderThreadSafe);

	// Arrows are emitted only inside the force volumes (snapped to world-grid nodes), so there is no grid
	// extent. This caps the total node count as a safety valve against a tiny cell size over a huge radius.
	static constexpr int32 MaxArrows = 262144;

	// ── Instance rings ─ DynamicWind.Debug.Ring.* ────────────────────────────────────────────────
	static TAutoConsoleVariable<bool> CVarRingEnable(
		TEXT("DynamicWind.Debug.Ring.Enable"), false,
		TEXT("Draw a ring at the base of every live per-instance track slot, coloured by lifecycle (driven / coasting / fading)."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarRingRadius(
		TEXT("DynamicWind.Debug.Ring.Radius"), 100.0f,
		TEXT("Radius (cm) of the ring drawn at the base of each live per-instance track slot."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<int32> CVarRingSegments(
		TEXT("DynamicWind.Debug.Ring.Segments"), 24,
		TEXT("Number of line segments used to approximate each ring (also the flutter disc in the bone view)."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarRingActiveSeconds(
		TEXT("DynamicWind.Debug.Ring.ActiveSeconds"), 0.05f,
		TEXT("A ring is drawn as actively driven (instance colour) if it was force-driven within this many seconds; ")
		TEXT("beyond that it is coasting through the grace window (transitioning colour) until the fade flag flips it to the decay colour."),
		ECVF_RenderThreadSafe);

	// ── Bone oscillators ─ DynamicWind.Debug.Bone.* ──────────────────────────────────────────────
	static TAutoConsoleVariable<bool> CVarBoneEnable(
		TEXT("DynamicWind.Debug.Bone.Enable"), false,
		TEXT("Draw per-bone oscillator state for the first N active instances: a sway vector per bone and a flutter-amplitude disc at its tip."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<int32> CVarBoneInstanceCount(
		TEXT("DynamicWind.Debug.Bone.InstanceCount"), 16,
		TEXT("How many active (promoted) instances to draw bone oscillators for, sampled stably across the track-slot pool."),
		ECVF_RenderThreadSafe);

	static constexpr int32 MaxBoneInstances = 1024;

	static TAutoConsoleVariable<float> CVarBoneSwayScale(
		TEXT("DynamicWind.Debug.Bone.SwayScale"), 100.0f,
		TEXT("Sway: world length (cm) drawn per radian of applied segment bend angle (curvature times segment length)."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarBoneFlutterScale(
		TEXT("DynamicWind.Debug.Bone.FlutterScale"), 100.0f,
		TEXT("Flutter: disc radius (cm) drawn per radian of applied segment flutter angle (curvature times segment length)."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarBoneThreshold(
		TEXT("DynamicWind.Debug.Bone.Threshold"), 0.01f,
		TEXT("Magnitude filter: hide bones whose curvature (radians per metre) is below this."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<float> CVarBoneClampThreshold(
		TEXT("DynamicWind.Debug.Bone.ClampThreshold"), 0.98f,
		TEXT("Fraction of the mode's enforced bend limit at/above which a hard-clamped mode is drawn in the clamp colour (red). Exact for ")
		TEXT("flutter (always hard-clamped) and rigid/hard-clamp sway bones; soft-limited sway bones never clamp."),
		ECVF_RenderThreadSafe);
}

class FDynamicWindDebugArrowVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindDebugArrowVS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindDebugArrowVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindForce>, Forces)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FVector4f>, ArrowPositions)
		SHADER_PARAMETER(uint32, NumForces)
		SHADER_PARAMETER(uint32, NumArrows)
		SHADER_PARAMETER(float, ArrowScale)
		SHADER_PARAMETER(float, ArrowMaxForce)
	END_SHADER_PARAMETER_STRUCT()
};

class FDynamicWindDebugRingVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindDebugRingVS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindDebugRingVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParameters, GPUScene)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindTrackSlot>, TrackSlots)
		SHADER_PARAMETER(uint32, NumTrackSlots)
		SHADER_PARAMETER(uint32, RingSegments)
		SHADER_PARAMETER(float, RingRadius)
		SHADER_PARAMETER(float, ActiveSeconds)
		SHADER_PARAMETER(FVector3f, InstanceColor)
		SHADER_PARAMETER(FVector3f, DecayColor)
		SHADER_PARAMETER(FVector3f, TransitioningColor)
	END_SHADER_PARAMETER_STRUCT()
};

class FDynamicWindDebugColorPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindDebugColorPS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindDebugColorPS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicWindDebugArrowPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindDebugArrowVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindDebugColorPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicWindDebugRingPassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindDebugRingVS::FParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindDebugColorPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FDynamicWindDebugArrowVS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "DebugArrowVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FDynamicWindDebugRingVS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "DebugRingVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FDynamicWindDebugColorPS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "DebugColorPS", SF_Pixel);

// --- Bone oscillator focus visualization ---------------------------------------------------------

class FDynamicWindFocusCollectCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindFocusCollectCS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindFocusCollectCS, FGlobalShader);

	// Single-thread dispatch (see FocusCollectCS in the .usf) -- a deterministic, exact scan, not a
	// per-slot parallel pass, so there is no thread-group size to tune here.

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		// Defines needed so the shared file (which references GetInstanceSceneData elsewhere) parses;
		// this entry does not itself touch GPUScene.
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindTrackSlot>, TrackSlots)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWFocusSlotList)
		SHADER_PARAMETER(uint32, NumTrackSlots)
		SHADER_PARAMETER(uint32, FocusInstanceCount)
	END_SHADER_PARAMETER_STRUCT()
};

// Both bone draw passes share this vertex parameter set (the sway and flutter entry points read the
// same buffers; the flutter pass additionally uses RingSegments / FlutterScale / FlutterColor, which
// are harmless extra bindings for the sway pass).
BEGIN_SHADER_PARAMETER_STRUCT(FDynamicWindFocusBoneVSParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneResourceParameters, GPUScene)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindTrackSlot>, TrackSlots)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindBendState>, BendStateBuffer)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindWorldState>, WorldStateBuffer)
	SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, BoneDataBuffer)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, FocusSlotList)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FUintVector2>, AssetBoneInfo)
	SHADER_PARAMETER(uint32, NumTrackSlots)
	SHADER_PARAMETER(uint32, NumAssetInfoEntries)
	SHADER_PARAMETER(uint32, FocusInstanceCount)
	SHADER_PARAMETER(uint32, FocusMaxNumBones)
	SHADER_PARAMETER(uint32, RingSegments)
	SHADER_PARAMETER(float, SwayScale)
	SHADER_PARAMETER(float, FlutterScale)
	SHADER_PARAMETER(float, OscillatorThreshold)
	SHADER_PARAMETER(float, ClampThreshold)
	SHADER_PARAMETER(FVector3f, SwayColor)
	SHADER_PARAMETER(FVector3f, FlutterColor)
	SHADER_PARAMETER(FVector3f, ClampColor)
END_SHADER_PARAMETER_STRUCT()

class FDynamicWindFocusSwayVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindFocusSwayVS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindFocusSwayVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	using FParameters = FDynamicWindFocusBoneVSParameters;
};

class FDynamicWindFocusFlutterVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDynamicWindFocusFlutterVS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindFocusFlutterVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("USE_GLOBAL_GPU_SCENE_DATA"), 1);
		OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	}

	using FParameters = FDynamicWindFocusBoneVSParameters;
};

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicWindFocusBonePassParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindFocusBoneVSParameters, VS)
	SHADER_PARAMETER_STRUCT_INCLUDE(FDynamicWindDebugColorPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()

IMPLEMENT_GLOBAL_SHADER(FDynamicWindFocusCollectCS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "FocusCollectCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FDynamicWindFocusSwayVS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "FocusSwayVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FDynamicWindFocusFlutterVS, "/Plugin/DynamicWind/DynamicWindDebugView.usf", "FocusFlutterVS", SF_Vertex);

FDynamicWindDebugViewExtension::FDynamicWindDebugViewExtension(const FAutoRegister& AutoRegister)
	: FSceneViewExtensionBase(AutoRegister)
{
	EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([]()
	{
		Instance = nullptr;
	});
}

FDynamicWindDebugViewExtension::~FDynamicWindDebugViewExtension()
{
	if (EnginePreExitHandle.IsValid())
	{
		FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
	}
}

void FDynamicWindDebugViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (PassId != EPostProcessingPass::VisualizeDepthOfField)
	{
		return;
	}

	if (DynamicWindDebug::CVarArrowEnable.GetValueOnAnyThread() || DynamicWindDebug::CVarRingEnable.GetValueOnAnyThread() || DynamicWindDebug::CVarBoneEnable.GetValueOnAnyThread())
	{
		InOutPassCallbacks.Add(FAfterPassCallbackDelegate::CreateRaw(this, &FDynamicWindDebugViewExtension::PostProcessPass_RenderThread));
	}
}

FScreenPassTexture FDynamicWindDebugViewExtension::PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& InOutInputs)
{
	FScreenPassTextureSlice SceneColorSlice = InOutInputs.GetInput(EPostProcessMaterialInput::SceneColor);
	check(SceneColorSlice.IsValid());

	FScreenPassTexture SceneColor(SceneColorSlice);
	FScreenPassRenderTarget Output = InOutInputs.OverrideOutput;

	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget(SceneColor.Texture, SceneColor.ViewRect, View.GetOverwriteLoadAction());
	}
	else
	{
		AddDrawTexturePass(GraphBuilder, View, SceneColorSlice, Output);
	}

	if (View.Family == nullptr || View.Family->Scene == nullptr)
	{
		return MoveTemp(Output);
	}

	FDynamicWindTransformProvider* Provider = FDynamicWindTransformProvider::FindForScene(View.Family->Scene);
	if (Provider == nullptr)
	{
		return MoveTemp(Output);
	}

	if (DynamicWindDebug::CVarArrowEnable.GetValueOnRenderThread())
	{
		RenderForceArrows(GraphBuilder, View, Output, *Provider);
	}

	if (DynamicWindDebug::CVarRingEnable.GetValueOnRenderThread())
	{
		RenderInstanceRings(GraphBuilder, View, Output, *Provider);
	}

	if (DynamicWindDebug::CVarBoneEnable.GetValueOnRenderThread())
	{
		RenderBoneOscillators(GraphBuilder, View, Output, *Provider);
	}

	return MoveTemp(Output);
}

void FDynamicWindDebugViewExtension::RenderForceArrows(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassRenderTarget& Output, const FDynamicWindTransformProvider& Provider)
{
	// Arrows exist only inside the force volumes, so there is nothing to draw without forces.
	const TArray<FDynamicWindForce>& Forces = Provider.GetForces();
	if (Forces.Num() == 0)
	{
		return;
	}

	const double CellSize = FMath::Max(1.0f, DynamicWindDebug::CVarArrowCellSize.GetValueOnRenderThread());

	// Enumerate the world-grid nodes (integer multiples of the cell size) that fall inside any force's
	// sphere, deduplicated so overlapping forces share a single arrow per node. This is camera-
	// independent: the arrows stay pinned to fixed world positions and only exist where wind does.
	TSet<FIntVector> Nodes;
	for (const FDynamicWindForce& Force : Forces)
	{
		if (Force.Radius <= 0.0f)
		{
			continue;
		}

		const FVector Origin(Force.Origin.X, Force.Origin.Y, Force.Origin.Z);
		const double Radius = Force.Radius;
		const double RadiusSq = Radius * Radius;

		const FIntVector MinNode(
			FMath::CeilToInt((Origin.X - Radius) / CellSize),
			FMath::CeilToInt((Origin.Y - Radius) / CellSize),
			FMath::CeilToInt((Origin.Z - Radius) / CellSize));
		const FIntVector MaxNode(
			FMath::FloorToInt((Origin.X + Radius) / CellSize),
			FMath::FloorToInt((Origin.Y + Radius) / CellSize),
			FMath::FloorToInt((Origin.Z + Radius) / CellSize));

		for (int32 Z = MinNode.Z; Z <= MaxNode.Z && Nodes.Num() < DynamicWindDebug::MaxArrows; ++Z)
		{
			for (int32 Y = MinNode.Y; Y <= MaxNode.Y && Nodes.Num() < DynamicWindDebug::MaxArrows; ++Y)
			{
				for (int32 X = MinNode.X; X <= MaxNode.X && Nodes.Num() < DynamicWindDebug::MaxArrows; ++X)
				{
					const FVector NodePos(X * CellSize, Y * CellSize, Z * CellSize);
					if (FVector::DistSquared(NodePos, Origin) <= RadiusSq)
					{
						Nodes.Add(FIntVector(X, Y, Z));
					}
				}
			}
		}
	}

	const uint32 NumArrows = static_cast<uint32>(Nodes.Num());
	if (NumArrows == 0)
	{
		return;
	}

	TArray<FVector4f> Positions;
	Positions.Reserve(Nodes.Num());
	for (const FIntVector& Node : Nodes)
	{
		Positions.Emplace(float(Node.X * CellSize), float(Node.Y * CellSize), float(Node.Z * CellSize), 0.0f);
	}

	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
	TShaderMapRef<FDynamicWindDebugArrowVS> VertexShader(ShaderMap);
	TShaderMapRef<FDynamicWindDebugColorPS> PixelShader(ShaderMap);
	if (VertexShader.IsNull() || PixelShader.IsNull())
	{
		return;
	}

	FRDGBufferRef ForceBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("DynamicWind.Debug.Forces"), Forces);
	FRDGBufferRef PositionBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("DynamicWind.Debug.ArrowPositions"), Positions);

	FDynamicWindDebugArrowPassParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindDebugArrowPassParameters>();
	PassParameters->VS.View = View.ViewUniformBuffer;
	PassParameters->VS.Forces = GraphBuilder.CreateSRV(ForceBuffer);
	PassParameters->VS.ArrowPositions = GraphBuilder.CreateSRV(PositionBuffer);
	PassParameters->VS.NumForces = static_cast<uint32>(Forces.Num());
	PassParameters->VS.NumArrows = NumArrows;
	PassParameters->VS.ArrowScale = DynamicWindDebug::CVarArrowScale.GetValueOnRenderThread();
	PassParameters->VS.ArrowMaxForce = DynamicWindDebug::CVarArrowMaxForce.GetValueOnRenderThread();
	PassParameters->PS.RenderTargets[0] = Output.GetRenderTargetBinding();

	const FIntRect ViewRect = Output.ViewRect;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicWindDebugForceArrows"),
		PassParameters,
		ERDGPassFlags::Raster,
		[VertexShader, PixelShader, PassParameters, ViewRect, NumArrows](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			FGraphicsPipelineStateInitializer GraphicsPSOInit;
			RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
			RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

			GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
			GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			GraphicsPSOInit.PrimitiveType = PT_LineList;
			GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			// Three line segments (shaft + two head barbs) per arrow.
			RHICmdList.DrawPrimitive(0, NumArrows * 3u, 1);
		});
}

void FDynamicWindDebugViewExtension::RenderInstanceRings(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassRenderTarget& Output, const FDynamicWindTransformProvider& Provider)
{
	const uint32 NumTrackSlots = Provider.GetNumTrackSlots();
	if (NumTrackSlots == 0)
	{
		return;
	}

	TRefCountPtr<FRDGPooledBuffer> TrackSlotsPooled = Provider.GetTrackSlotsPooledBuffer();
	if (!TrackSlotsPooled.IsValid())
	{
		return;
	}

	FScene* Scene = View.Family->Scene->GetRenderScene();
	if (Scene == nullptr)
	{
		return;
	}

	const uint32 RingSegments = static_cast<uint32>(FMath::Clamp(DynamicWindDebug::CVarRingSegments.GetValueOnRenderThread(), 3, 256));

	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
	TShaderMapRef<FDynamicWindDebugRingVS> VertexShader(ShaderMap);
	TShaderMapRef<FDynamicWindDebugColorPS> PixelShader(ShaderMap);
	if (VertexShader.IsNull() || PixelShader.IsNull())
	{
		return;
	}

	// The track-slot pool is an external (persistent) buffer. If the provider already registered it
	// into this graph this frame, reuse that in-graph reference so the read is ordered after the
	// simulation writes; otherwise register it fresh (reads the previous frame's state, fine for debug).
	FRDGBufferRef TrackSlotsRDG = GraphBuilder.FindExternalBuffer(TrackSlotsPooled.GetReference());
	if (TrackSlotsRDG == nullptr)
	{
		TrackSlotsRDG = GraphBuilder.RegisterExternalBuffer(TrackSlotsPooled);
	}

	FDynamicWindDebugRingPassParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindDebugRingPassParameters>();
	PassParameters->VS.View = View.ViewUniformBuffer;
	PassParameters->VS.GPUScene = Scene->GPUScene.GetShaderParameters(GraphBuilder);
	PassParameters->VS.TrackSlots = GraphBuilder.CreateSRV(TrackSlotsRDG);
	PassParameters->VS.NumTrackSlots = NumTrackSlots;
	PassParameters->VS.RingSegments = RingSegments;
	PassParameters->VS.RingRadius = DynamicWindDebug::CVarRingRadius.GetValueOnRenderThread();
	PassParameters->VS.ActiveSeconds = DynamicWindDebug::CVarRingActiveSeconds.GetValueOnRenderThread();
	PassParameters->VS.InstanceColor = FVector3f(0.10f, 0.90f, 0.20f);       // steady instance — green
	PassParameters->VS.DecayColor = FVector3f(0.90f, 0.15f, 0.10f);          // decaying — red
	PassParameters->VS.TransitioningColor = FVector3f(0.95f, 0.85f, 0.10f);  // coasting after force-driven activity - yellow
	PassParameters->PS.RenderTargets[0] = Output.GetRenderTargetBinding();

	const FIntRect ViewRect = Output.ViewRect;
	const uint32 LineCount = NumTrackSlots * RingSegments;

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("DynamicWindDebugInstanceRings"),
		PassParameters,
		ERDGPassFlags::Raster,
		[VertexShader, PixelShader, PassParameters, ViewRect, LineCount](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			FGraphicsPipelineStateInitializer GraphicsPSOInit;
			RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
			RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

			GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
			GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			GraphicsPSOInit.PrimitiveType = PT_LineList;
			GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

			RHICmdList.DrawPrimitive(0, LineCount, 1);
		});
}

void FDynamicWindDebugViewExtension::RenderBoneOscillators(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassRenderTarget& Output, FDynamicWindTransformProvider& Provider)
{
	TArray<FDynamicWindTransformProvider::FDebugAssetDesc> Assets;
	Provider.GetDebugAssets(Assets);
	if (Assets.Num() == 0)
	{
		return;
	}

	const uint32 NumTrackSlots = Provider.GetNumTrackSlots();
	if (NumTrackSlots == 0)
	{
		return;
	}

	// Build a per-AssetId table (NumBones, BoneDataOffset) so any collected slot can resolve its own bone
	// layout, and find the max bone count across assets — the per-instance stride used by the draw.
	uint32 MaxAssetInfoIndex = 0;
	uint32 MaxNumBones = 0;
	for (const FDynamicWindTransformProvider::FDebugAssetDesc& A : Assets)
	{
		MaxAssetInfoIndex = FMath::Max(MaxAssetInfoIndex, A.AssetInfoIndex);
		MaxNumBones = FMath::Max(MaxNumBones, A.NumBones);
	}
	if (MaxNumBones == 0)
	{
		return;
	}

	const uint32 NumAssetInfoEntries = MaxAssetInfoIndex + 1;
	TArray<FUintVector2> AssetBoneInfoData;
	AssetBoneInfoData.SetNumZeroed(NumAssetInfoEntries);
	for (const FDynamicWindTransformProvider::FDebugAssetDesc& A : Assets)
	{
		AssetBoneInfoData[A.AssetInfoIndex] = FUintVector2(A.NumBones, A.BoneDataOffset);
	}

	TRefCountPtr<FRDGPooledBuffer> TrackSlotsPooled = Provider.GetTrackSlotsPooledBuffer();
	TRefCountPtr<FRDGPooledBuffer> BendStatePooled = Provider.GetBendStatePooledBuffer();
	TRefCountPtr<FRDGPooledBuffer> WorldStatePooled = Provider.GetWorldStatePooledBuffer();
	if (!TrackSlotsPooled.IsValid() || !BendStatePooled.IsValid() || !WorldStatePooled.IsValid())
	{
		return;
	}

	FScene* Scene = View.Family->Scene->GetRenderScene();
	if (Scene == nullptr)
	{
		return;
	}

	auto RegisterExternal = [&GraphBuilder](const TRefCountPtr<FRDGPooledBuffer>& Pooled) -> FRDGBufferRef
	{
		FRDGBufferRef Ref = GraphBuilder.FindExternalBuffer(Pooled.GetReference());
		return Ref != nullptr ? Ref : GraphBuilder.RegisterExternalBuffer(Pooled);
	};

	FRDGBufferRef TrackSlotsRDG = RegisterExternal(TrackSlotsPooled);
	FRDGBufferRef BendStateRDG = RegisterExternal(BendStatePooled);
	FRDGBufferRef WorldStateRDG = RegisterExternal(WorldStatePooled);
	FRDGBufferRef BoneDataRDG = Provider.RegisterBoneDataBuffer(GraphBuilder);
	if (BoneDataRDG == nullptr)
	{
		return;
	}

	FRDGBufferRef AssetBoneInfoRDG = CreateStructuredBuffer(GraphBuilder, TEXT("DynamicWind.Debug.AssetBoneInfo"), AssetBoneInfoData);

	const FGPUSceneResourceParameters GPUSceneParams = Scene->GPUScene.GetShaderParameters(GraphBuilder);
	const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());

	const uint32 FocusInstanceCount = static_cast<uint32>(FMath::Clamp(
		DynamicWindDebug::CVarBoneInstanceCount.GetValueOnRenderThread(), 1, DynamicWindDebug::MaxBoneInstances));

	// Stable selection of the first N active slots across the slot pool (0xFFFFFFFF = empty slot); see FocusCollectCS.
	FRDGBufferRef SlotListBuffer = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), FocusInstanceCount), TEXT("DynamicWind.Debug.FocusSlotList"));
	FRDGBufferUAVRef SlotListUAV = GraphBuilder.CreateUAV(SlotListBuffer);
	AddClearUAVPass(GraphBuilder, SlotListUAV, 0xFFFFFFFFu);

	{
		TShaderMapRef<FDynamicWindFocusCollectCS> ComputeShader(ShaderMap);
		if (ComputeShader.IsNull())
		{
			return;
		}

		FDynamicWindFocusCollectCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindFocusCollectCS::FParameters>();
		PassParameters->TrackSlots = GraphBuilder.CreateSRV(TrackSlotsRDG);
		PassParameters->RWFocusSlotList = SlotListUAV;
		PassParameters->NumTrackSlots = NumTrackSlots;
		PassParameters->FocusInstanceCount = FocusInstanceCount;

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("DynamicWindDebugFocusCollect"),
			ComputeShader, PassParameters, FIntVector(1, 1, 1));
	}

	TShaderMapRef<FDynamicWindFocusSwayVS> SwayVS(ShaderMap);
	TShaderMapRef<FDynamicWindFocusFlutterVS> FlutterVS(ShaderMap);
	TShaderMapRef<FDynamicWindDebugColorPS> PixelShader(ShaderMap);
	if (SwayVS.IsNull() || FlutterVS.IsNull() || PixelShader.IsNull())
	{
		return;
	}

	const float SwayScale = DynamicWindDebug::CVarBoneSwayScale.GetValueOnRenderThread();
	const float FlutterScale = DynamicWindDebug::CVarBoneFlutterScale.GetValueOnRenderThread();
	const float Threshold = DynamicWindDebug::CVarBoneThreshold.GetValueOnRenderThread();
	const uint32 RingSegments = static_cast<uint32>(FMath::Clamp(DynamicWindDebug::CVarRingSegments.GetValueOnRenderThread(), 3, 256));
	const FIntRect ViewRect = Output.ViewRect;

	// Shared vertex-stage bindings for both bone draw passes.
	auto FillVSParameters = [&](FDynamicWindFocusBoneVSParameters& VS)
	{
		VS.View = View.ViewUniformBuffer;
		VS.GPUScene = GPUSceneParams;
		VS.TrackSlots = GraphBuilder.CreateSRV(TrackSlotsRDG);
		VS.BendStateBuffer = GraphBuilder.CreateSRV(BendStateRDG);
		VS.WorldStateBuffer = GraphBuilder.CreateSRV(WorldStateRDG);
		VS.BoneDataBuffer = GraphBuilder.CreateSRV(BoneDataRDG);
		VS.FocusSlotList = GraphBuilder.CreateSRV(SlotListBuffer);
		VS.AssetBoneInfo = GraphBuilder.CreateSRV(AssetBoneInfoRDG);
		VS.NumTrackSlots = NumTrackSlots;
		VS.NumAssetInfoEntries = NumAssetInfoEntries;
		VS.FocusInstanceCount = FocusInstanceCount;
		VS.FocusMaxNumBones = MaxNumBones;
		VS.RingSegments = RingSegments;
		VS.SwayScale = SwayScale;
		VS.FlutterScale = FlutterScale;
		VS.OscillatorThreshold = Threshold;
		VS.ClampThreshold = DynamicWindDebug::CVarBoneClampThreshold.GetValueOnRenderThread();
		VS.SwayColor = FVector3f(0.20f, 0.70f, 1.00f);    // sway — cyan
		VS.FlutterColor = FVector3f(1.00f, 0.55f, 0.10f); // flutter — orange
		VS.ClampColor = FVector3f(1.00f, 0.05f, 0.05f);   // clamped — red
	};

	auto AddBoneLinePass = [&](const TCHAR* PassName, auto VertexShader, FDynamicWindFocusBonePassParameters* PassParameters, uint32 LineCount)
	{
		GraphBuilder.AddPass(
			RDG_EVENT_NAME("%s", PassName),
			PassParameters,
			ERDGPassFlags::Raster,
			[VertexShader, PixelShader, PassParameters, ViewRect, LineCount](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				RHICmdList.SetViewport(ViewRect.Min.X, ViewRect.Min.Y, 0.0f, ViewRect.Max.X, ViewRect.Max.Y, 1.0f);

				GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				GraphicsPSOInit.PrimitiveType = PT_LineList;
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

				RHICmdList.DrawPrimitive(0, LineCount, 1);
			});
	};

	// Sway vectors: one arrow (three line segments) per bone, for each of the N collected instances.
	{
		FDynamicWindFocusBonePassParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindFocusBonePassParameters>();
		FillVSParameters(PassParameters->VS);
		PassParameters->PS.RenderTargets[0] = Output.GetRenderTargetBinding();
		AddBoneLinePass(TEXT("DynamicWindDebugBoneSway"), SwayVS, PassParameters, FocusInstanceCount * MaxNumBones * 3u);
	}

	// Flutter amplitude discs at the sway tips: one ring per bone, for each of the N collected instances.
	{
		FDynamicWindFocusBonePassParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindFocusBonePassParameters>();
		FillVSParameters(PassParameters->VS);
		PassParameters->PS.RenderTargets[0] = Output.GetRenderTargetBinding();
		AddBoneLinePass(TEXT("DynamicWindDebugBoneFlutter"), FlutterVS, PassParameters, FocusInstanceCount * MaxNumBones * RingSegments);
	}
}

#endif
