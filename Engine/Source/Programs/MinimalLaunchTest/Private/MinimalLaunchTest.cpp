// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Draws a triangle in the window, with shaders from the cooked global shader map. It shows that the RHI and the
// global shaders work without Engine. Run CookGlobalShaders.bat once to cook the shaders.

#include "GlobalShader.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "MainLoopContext.h"
#include "MainLoopStepIds.h"
#include "MainLoopWindowSettings.h"
#include "Modules/ModuleManager.h"
#include "OneColorShader.h"
#include "PipelineStateCache.h"
#include "RenderUtils.h"
#include "RHIResourceUtils.h"
#include "RHIStaticStates.h"
#include "ShaderParameterUtils.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, MinimalLaunchTest);

static void DrawTestTriangle(FRHICommandListImmediate& RHICmdList, FIntPoint /*ViewportSize*/)
{
	static const FVector4f Vertices[] =
	{
		FVector4f(0.0f, 0.5f, 0.0f, 1.0f),
		FVector4f(0.5f, -0.5f, 0.0f, 1.0f),
		FVector4f(-0.5f, -0.5f, 0.0f, 1.0f),
	};

	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
	TShaderMapRef<TOneColorVS<true>> VertexShader(ShaderMap);
	TOneColorPixelShaderMRT::FPermutationDomain Permutation;
	Permutation.Set<TOneColorPixelShaderMRT::TOneColorPixelShaderNumOutputs>(1);
	TShaderMapRef<TOneColorPixelShaderMRT> PixelShader(ShaderMap, Permutation);

	FGraphicsPipelineStateInitializer PipelineState;
	RHICmdList.ApplyCachedRenderTargets(PipelineState);
	PipelineState.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
	PipelineState.BlendState = TStaticBlendState<>::GetRHI();
	PipelineState.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
	PipelineState.BoundShaderState.VertexDeclarationRHI = GetVertexDeclarationFVector4();
	PipelineState.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
	PipelineState.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
	PipelineState.PrimitiveType = PT_TriangleList;
	SetGraphicsPipelineState(RHICmdList, PipelineState, 0);

	SetShaderParametersLegacyVS(RHICmdList, VertexShader, 0.0f);
	TOneColorPixelShaderMRT::FParameters PixelParameters;
	PixelShader->FillParameters(PixelParameters, &FLinearColor::Green, 1);
	SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PixelParameters);

	FBufferRHIRef VertexBuffer = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("TestTriangle"), EBufferUsageFlags::Volatile, MakeConstArrayView(Vertices));
	RHICmdList.SetStreamSource(0, VertexBuffer, 0);
	RHICmdList.DrawPrimitive(0, 1, 1);
}

static void TestTriangleStep(UE::MainLoop::FContext& Context)
{
	// CookGlobalShaders.bat keeps the shader code in the cache file, so there is no shader library to open.
	FCoreDelegates::TSConfigReadyForUse().AddLambda([]
	{
		GConfig->SetBool(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("bShareMaterialShaderCode"), false, GGameIni);
	});
	Context.Add<UE::MainLoop::FWindowSettings>(UE::MainLoop::Steps::WindowSettings).Draw = DrawTestTriangle;
}

// Nothing loads this module by name, so the step registers without one. It runs before the config is read.
static UE::MainLoop::FAutoStep GTestTriangleStep({
	.Id = "TestTriangle",
	.Function = TestTriangleStep,
	.Before = { UE::MainLoop::Steps::Config, UE::MainLoop::Steps::PlatformApplication },
}, nullptr);
