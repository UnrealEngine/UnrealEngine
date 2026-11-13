// Copyright Epic Games, Inc. All Rights Reserved.
// Tests of the WebGPU RHI through UE's RHI command lists, each into a 256x256
// offscreen target read back with ReadSurfaceData. Prints one line per test and WEBGPUHELLO PASS or WEBGPUHELLO FAIL <test>.
// Natively: Dawn on D3D12. In the browser: emdawnwebgpu; with -present the T2 triangle also goes to the page's canvas.

#include "CoreMinimal.h"
#include "RequiredProgramMainCPPInclude.h"
#include "DynamicRHI.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResourceUtils.h"
#include "Containers/DynamicRHIResourceArray.h"
#include "RHIStaticStates.h"
#include "PipelineStateCache.h"
#include "RenderResource.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Modules/ModuleManager.h"
#include "Misc/CommandLine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "WebGPUShaderCode.h"
#include "WebGPURHI.h"
#include "WebGPUPrivate.h"   // T15 and the Dawn probe: the RHI's executor and device
#if PLATFORM_WASM
#include "WasmStartup.h"
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWebGPUHello, Log, All);

IMPLEMENT_APPLICATION(WebGPUHello, "WebGPUHello");

namespace
{
	constexpr int32 TestSize = 256;
	int32 GFailures = 0;
	FString GFirstFailure;

	void Report(const TCHAR* Name, bool bPassed, const FString& Detail)
	{
		const FString Line = FString::Printf(TEXT("WEBGPUHELLO %s %s %s"), bPassed ? TEXT("test-pass") : TEXT("test-fail"), Name, *Detail);
		FPlatformMisc::LocalPrint(*Line);
		UE_LOGF(LogWebGPUHello, Display, "%ls", *Line);
		if (!bPassed && GFailures++ == 0)
		{
			GFirstFailure = Name;
		}
	}

	bool Near(FColor A, FColor B, int32 Tolerance = 3)
	{
		return FMath::Abs(int32(A.R) - B.R) <= Tolerance && FMath::Abs(int32(A.G) - B.G) <= Tolerance && FMath::Abs(int32(A.B) - B.B) <= Tolerance && FMath::Abs(int32(A.A) - B.A) <= Tolerance;
	}

	FString ColorText(FColor C) { return FString::Printf(TEXT("(%d,%d,%d,%d)"), C.R, C.G, C.B, C.A); }

	/** Writes a PPM next to the log (no image libraries in this program) */
	void SaveImage(const TCHAR* Name, const TArray<FColor>& Pixels, int32 Width, int32 Height)
	{
		TArray<uint8> Bytes;
		const FAnsiString Header = FAnsiString::Printf("P6\n%d %d\n255\n", Width, Height);
		Bytes.Append(reinterpret_cast<const uint8*>(*Header), Header.Len());
		for (const FColor& C : Pixels) { Bytes.Add(C.R); Bytes.Add(C.G); Bytes.Add(C.B); }
		FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("WebGPUHello"), FString(Name) + TEXT(".ppm")));
	}

	// ------------------------------------------------------------------------------------------------------------------
	// Shaders (hand-written WGSL in the RHI's container format)

	FWebGPUShaderBinding UniformBinding(uint8 Group, uint8 Binding, uint32 Bytes)
	{
		FWebGPUShaderBinding B; B.Group = Group; B.Binding = Binding; B.Kind = EWebGPUBindingKind::UniformBuffer; B.bPackedGlobals = 1; B.UniformSize = Bytes; return B;
	}

	FWebGPUShaderBinding TextureBinding(uint8 Group, uint8 Binding, uint16 Index)
	{
		FWebGPUShaderBinding B; B.Group = Group; B.Binding = Binding; B.Kind = EWebGPUBindingKind::SampledTexture; B.UEIndex = Index; return B;
	}

	FWebGPUShaderBinding SamplerBinding(uint8 Group, uint8 Binding, uint16 Index)
	{
		FWebGPUShaderBinding B; B.Group = Group; B.Binding = Binding; B.Kind = EWebGPUBindingKind::Sampler; B.UEIndex = Index; return B;
	}

	FWebGPUShaderBinding StorageBinding(uint8 Group, uint8 Binding, uint16 Index)
	{
		FWebGPUShaderBinding B; B.Group = Group; B.Binding = Binding; B.Kind = EWebGPUBindingKind::StorageBuffer; B.UEIndex = Index; return B;
	}

	// A read-only storage buffer bound through an SRV (T13's scatter source and instance data)
	FWebGPUShaderBinding StorageReadBinding(uint8 Group, uint8 Binding, uint16 Index)
	{
		FWebGPUShaderBinding B; B.Group = Group; B.Binding = Binding; B.Kind = EWebGPUBindingKind::StorageBufferRead; B.UEIndex = Index; return B;
	}

	template <typename TShaderRef>
	TShaderRef MakeShader(EWebGPUShaderStage Stage, const char* Wgsl, TArray<FWebGPUShaderBinding> Bindings = {}, TArray<FWebGPUVertexInput> Inputs = {}, const char* Entry = "main")
	{
		TArray<uint8> Code = WebGPUWriteShaderCode(Stage, Bindings, Inputs, FAnsiStringView(Entry), FAnsiStringView(Wgsl));
		// An empty optional-data trailer, as the shader compiler finalizes every shader (its size counts itself)
		const int32 OptionalDataSize = sizeof(int32);
		Code.Append(reinterpret_cast<const uint8*>(&OptionalDataSize), sizeof(OptionalDataSize));
		const FRHICreateShaderDesc Desc(Code);
		TShaderRef Shader;
		if constexpr (std::is_same_v<TShaderRef, FVertexShaderRHIRef>) { Shader = RHICreateVertexShader(Desc); }
		else if constexpr (std::is_same_v<TShaderRef, FPixelShaderRHIRef>) { Shader = RHICreatePixelShader(Desc); }
		else { Shader = RHICreateComputeShader(Desc); }
		// the RHI keys pipelines by the shader's hash, as the shader compiler sets it: by its code here, so shaders that differ
		// only in their WGSL text (T19's generated ones) get pipelines of their own
		if (Shader)
		{
			Shader->SetHash(FShaderHash(FXxHash64::HashBuffer(Code.GetData(), Code.Num())));
		}
		return Shader;
	}

	// Positions in clip space from a vertex buffer (attribute 0, float2) and a color from the packed globals
	const char* VSPositions = R"WGSL(
struct Globals { Offset : vec4f, Color : vec4f };
@group(0) @binding(0) var<uniform> G : Globals;
struct Out { @builtin(position) Pos : vec4f, @location(0) Color : vec4f };
@vertex fn main(@location(0) P : vec3f) -> Out {
	var O : Out;
	O.Pos = vec4f(P.xy * G.Offset.w + G.Offset.xy, P.z, 1.0);
	O.Color = G.Color;
	return O;
})WGSL";

	const char* PSColor = R"WGSL(
@fragment fn main(@location(0) Color : vec4f) -> @location(0) vec4f { return Color; })WGSL";

	// A full-target quad from the vertex index, with UVs, for texture sampling
	const char* VSQuad = R"WGSL(
struct Out { @builtin(position) Pos : vec4f, @location(0) Uv : vec2f };
@vertex fn main(@builtin(vertex_index) Id : u32) -> Out {
	var Corners = array<vec2f, 6>(vec2f(0,0), vec2f(1,0), vec2f(0,1), vec2f(0,1), vec2f(1,0), vec2f(1,1));
	let C = Corners[Id];
	var O : Out;
	O.Pos = vec4f(C.x * 2.0 - 1.0, 1.0 - C.y * 2.0, 0.5, 1.0);
	O.Uv = C;
	return O;
})WGSL";

	const char* PSTexture = R"WGSL(
@group(1) @binding(0) var T : texture_2d<f32>;
@group(1) @binding(1) var S : sampler;
@fragment fn main(@location(0) Uv : vec2f) -> @location(0) vec4f { return textureSample(T, S, Uv); })WGSL";

	const char* CSFill = R"WGSL(
@group(0) @binding(0) var<storage, read_write> Data : array<u32>;
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) Id : vec3u) {
	if (Id.x < arrayLength(&Data)) { Data[Id.x] = Id.x * 3u + 7u; }
})WGSL";

	struct FShaders
	{
		FVertexShaderRHIRef Positions, Quad;
		FPixelShaderRHIRef Color, Texture;
		FComputeShaderRHIRef Fill;
		FVertexDeclarationRHIRef Float3;
	} GShaders;

	void CreateShaders()
	{
		TArray<FWebGPUVertexInput> PositionInput;
		PositionInput.Add({ 0, 0, 3, 0 });
		GShaders.Positions = MakeShader<FVertexShaderRHIRef>(EWebGPUShaderStage::Vertex, VSPositions, { UniformBinding(0, 0, 32) }, PositionInput);
		GShaders.Color = MakeShader<FPixelShaderRHIRef>(EWebGPUShaderStage::Pixel, PSColor);
		GShaders.Quad = MakeShader<FVertexShaderRHIRef>(EWebGPUShaderStage::Vertex, VSQuad);
		GShaders.Texture = MakeShader<FPixelShaderRHIRef>(EWebGPUShaderStage::Pixel, PSTexture, { TextureBinding(1, 0, 0), SamplerBinding(1, 1, 0) });
		GShaders.Fill = MakeShader<FComputeShaderRHIRef>(EWebGPUShaderStage::Compute, CSFill, { StorageBinding(0, 0, 0) });
		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(0, 0, VET_Float3, 0, sizeof(FVector3f)));
		GShaders.Float3 = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
	}

	// ------------------------------------------------------------------------------------------------------------------
	// Helpers

	FTextureRHIRef MakeTarget(FRHICommandListImmediate& RHICmdList, const TCHAR* Name, EPixelFormat Format = PF_R8G8B8A8, FLinearColor Clear = FLinearColor::Black, int32 Samples = 1)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(Name, TestSize, TestSize, Format)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource)
			.SetClearValue(FClearValueBinding(Clear)).SetNumSamples(Samples).SetInitialState(ERHIAccess::RTV);
		return RHICmdList.CreateTexture(Desc);
	}

	FTextureRHIRef MakeDepth(FRHICommandListImmediate& RHICmdList)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("Depth"), TestSize, TestSize, PF_DepthStencil)
			.SetFlags(ETextureCreateFlags::DepthStencilTargetable).SetClearValue(FClearValueBinding::DepthZero).SetInitialState(ERHIAccess::DSVWrite);
		return RHICmdList.CreateTexture(Desc);
	}

	TArray<FColor> Read(FRHICommandListImmediate& RHICmdList, FRHITexture* Texture)
	{
		TArray<FColor> Pixels;
		RHICmdList.ReadSurfaceData(Texture, FIntRect(0, 0, TestSize, TestSize), Pixels, FReadSurfaceDataFlags());
		return Pixels;
	}

	FColor At(const TArray<FColor>& Pixels, int32 X, int32 Y) { return Pixels.IsValidIndex(Y * TestSize + X) ? Pixels[Y * TestSize + X] : FColor(1, 2, 3, 4); }

	FBufferRHIRef MakeVertices(FRHICommandListImmediate& RHICmdList, TConstArrayView<FVector3f> Vertices)
	{
		return UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("Vertices"), Vertices);
	}

	void SetColorPipeline(FRHICommandListImmediate& RHICmdList, FRHITexture* Target, ERasterizerCullMode Cull = CM_None, bool bDepth = false, int32 Samples = 1)
	{
		FGraphicsPipelineStateInitializer Init;
		RHICmdList.ApplyCachedRenderTargets(Init);
		Init.BoundShaderState.VertexDeclarationRHI = GShaders.Float3;
		Init.BoundShaderState.VertexShaderRHI = GShaders.Positions;
		Init.BoundShaderState.PixelShaderRHI = GShaders.Color;
		Init.BlendState = TStaticBlendState<>::GetRHI();
		Init.RasterizerState = Cull == CM_CW ? TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI() : (Cull == CM_CCW ? TStaticRasterizerState<FM_Solid, CM_CCW>::GetRHI() : TStaticRasterizerState<FM_Solid, CM_None>::GetRHI());
		Init.DepthStencilState = bDepth ? TStaticDepthStencilState<true, CF_Greater>::GetRHI() : TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Init.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Init, 0);
	}

	void SetGlobals(FRHICommandListImmediate& RHICmdList, FVector4f Offset, FLinearColor Color)
	{
		const float Data[8] = { Offset.X, Offset.Y, Offset.Z, Offset.W, Color.R, Color.G, Color.B, Color.A };
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetShaderParameter(0, 0, sizeof(Data), Data);
		RHICmdList.SetBatchedShaderParameters(GShaders.Positions.GetReference(), Parameters);
	}

	// ------------------------------------------------------------------------------------------------------------------
	// Tests

	void T1Clear(FRHICommandListImmediate& RHICmdList)
	{
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T1"), PF_R8G8B8A8, FLinearColor(0.0f, 0.5f, 1.0f, 1.0f));
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T1"));
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor C = At(Pixels, 10, 10);
		Report(TEXT("T1-clear"), Near(C, FColor(0, 128, 255, 255), 2), ColorText(C));
		SaveImage(TEXT("T1"), Pixels, TestSize, TestSize);
	}

	FTextureRHIRef GTriangleTarget;

	void DrawTriangle(FRHICommandListImmediate& RHICmdList, FRHITexture* Target, ERenderTargetActions Actions = ERenderTargetActions::Clear_Store)
	{
		const FVector3f Vertices[3] = { FVector3f(-0.5f, -0.5f, 0.5f), FVector3f(0.0f, 0.5f, 0.5f), FVector3f(0.5f, -0.5f, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FRHIRenderPassInfo Pass(Target, Actions);
		RHICmdList.BeginRenderPass(Pass, TEXT("Triangle"));
		SetColorPipeline(RHICmdList, Target);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(1, 0, 0, 1));
		RHICmdList.SetStreamSource(0, VB, 0);
		RHICmdList.DrawPrimitive(0, 1, 1);
		RHICmdList.EndRenderPass();
	}

	void T2Triangle(FRHICommandListImmediate& RHICmdList)
	{
		GTriangleTarget = MakeTarget(RHICmdList, TEXT("T2"), PF_R8G8B8A8, FLinearColor(0, 0, 0, 1));
		DrawTriangle(RHICmdList, GTriangleTarget);
		const TArray<FColor> Pixels = Read(RHICmdList, GTriangleTarget);
		const FColor Center = At(Pixels, 128, 128), Corner = At(Pixels, 5, 5);
		Report(TEXT("T2-triangle"), Near(Center, FColor(255, 0, 0, 255)) && Near(Corner, FColor(0, 0, 0, 255)), FString::Printf(TEXT("center %s corner %s"), *ColorText(Center), *ColorText(Corner)));
		SaveImage(TEXT("T2"), Pixels, TestSize, TestSize);
	}

	void T3Winding(FRHICommandListImmediate& RHICmdList)
	{
		// Left: clockwise on screen. Right: counter-clockwise. CM_CW culls the clockwise one: D3D12 sets FrontCounterClockwise
		// and maps CM_CW to D3D12_CULL_MODE_BACK, as the RHI does (this test predated it)
		const FVector3f Vertices[6] = {
			FVector3f(-0.9f, -0.5f, 0.5f), FVector3f(-0.5f, 0.5f, 0.5f), FVector3f(-0.1f, -0.5f, 0.5f),
			FVector3f(0.1f, -0.5f, 0.5f), FVector3f(0.9f, -0.5f, 0.5f), FVector3f(0.5f, 0.5f, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T3"));
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T3"));
		SetColorPipeline(RHICmdList, Target, CM_CW);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(0, 1, 0, 1));
		RHICmdList.SetStreamSource(0, VB, 0);
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor Left = At(Pixels, 64, 140), Right = At(Pixels, 192, 140);
		Report(TEXT("T3-winding"), Near(Left, FColor(0, 0, 0, 255)) && Near(Right, FColor(0, 255, 0, 255)), FString::Printf(TEXT("cw %s ccw %s"), *ColorText(Left), *ColorText(Right)));
		SaveImage(TEXT("T3"), Pixels, TestSize, TestSize);
	}

	void T4Depth(FRHICommandListImmediate& RHICmdList)
	{
		// Reversed Z, compare greater: the near quad (z 0.75) wins over a far one (z 0.25) drawn before and after it;
		// the second far draw fails its equal depth everywhere, so the far-only area keeps the first draw's red
		auto Quad = [](float X0, float X1, float Z) { return TArray<FVector3f>{ FVector3f(X0, -0.5f, Z), FVector3f(X0, 0.5f, Z), FVector3f(X1, -0.5f, Z), FVector3f(X1, -0.5f, Z), FVector3f(X0, 0.5f, Z), FVector3f(X1, 0.5f, Z) }; };
		TArray<FVector3f> Vertices = Quad(-0.8f, 0.4f, 0.25f);
		Vertices.Append(Quad(-0.4f, 0.8f, 0.75f));
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T4"));
		FTextureRHIRef Depth = MakeDepth(RHICmdList);
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store, Depth, EDepthStencilTargetActions::ClearDepthStencil_StoreDepthStencil);
		RHICmdList.BeginRenderPass(Pass, TEXT("T4"));
		SetColorPipeline(RHICmdList, Target, CM_None, true);
		RHICmdList.SetStreamSource(0, VB, 0);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(1, 0, 0, 1));
		RHICmdList.DrawPrimitive(0, 2, 1);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(0, 1, 0, 1));
		RHICmdList.DrawPrimitive(6, 2, 1);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(0, 0, 1, 1));
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor FarOnly = At(Pixels, 50, 128), Overlap = At(Pixels, 128, 128), NearOnly = At(Pixels, 210, 128);
		Report(TEXT("T4-depth"), Near(FarOnly, FColor(255, 0, 0, 255)) && Near(Overlap, FColor(0, 255, 0, 255)) && Near(NearOnly, FColor(0, 255, 0, 255)),
			FString::Printf(TEXT("far %s overlap %s near %s"), *ColorText(FarOnly), *ColorText(Overlap), *ColorText(NearOnly)));
		SaveImage(TEXT("T4"), Pixels, TestSize, TestSize);
	}

	FTextureRHIRef MakeChecker(FRHICommandListImmediate& RHICmdList, int32 Cells)
	{
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("Checker"), Cells, Cells, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask).SetInitActionInitializer();
		FRHITextureInitializer Initializer = RHICmdList.CreateTextureInitializer(Desc);
		FRHITextureSubresourceInitializer Mip = Initializer.GetTexture2DSubresource(0);
		for (int32 Y = 0; Y < Cells; ++Y)
		{
			for (int32 X = 0; X < Cells; ++X)
			{
				const FColor C = ((X + Y) & 1) ? FColor(255, 255, 255, 255) : FColor(255, 0, 255, 255);
				FMemory::Memcpy(static_cast<uint8*>(Mip.Data) + Y * Mip.Stride + X * 4, &C, 4);
			}
		}
		return Initializer.Finalize();
	}

	void DrawTextured(FRHICommandListImmediate& RHICmdList, FRHITexture* Target, FRHITexture* Source, FRHISamplerState* Sampler)
	{
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("Textured"));
		FGraphicsPipelineStateInitializer Init;
		RHICmdList.ApplyCachedRenderTargets(Init);
		Init.BoundShaderState.VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(FVertexDeclarationElementList());
		Init.BoundShaderState.VertexShaderRHI = GShaders.Quad;
		Init.BoundShaderState.PixelShaderRHI = GShaders.Texture;
		Init.BlendState = TStaticBlendState<>::GetRHI();
		Init.RasterizerState = TStaticRasterizerState<>::GetRHI();
		Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Init.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Init, 0);
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetShaderTexture(0, Source);
		Parameters.SetShaderSampler(0, Sampler);
		RHICmdList.SetBatchedShaderParameters(GShaders.Texture.GetReference(), Parameters);
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
	}

	void T12DepthSample(FRHICommandListImmediate& RHICmdList)
	{
		// A depth buffer written by a draw (quad at z 0.75, cleared to 0), then sampled as a float texture: what the mobile
		// renderer's fog, decals and the texture visualizer do with the scene depth
		auto Quad = [](float X0, float X1, float Z) { return TArray<FVector3f>{ FVector3f(X0, -0.5f, Z), FVector3f(X0, 0.5f, Z), FVector3f(X1, -0.5f, Z), FVector3f(X1, -0.5f, Z), FVector3f(X0, 0.5f, Z), FVector3f(X1, 0.5f, Z) }; };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Quad(-0.5f, 0.5f, 0.75f));
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T12"));
		const FRHITextureCreateDesc DepthDesc = FRHITextureCreateDesc::Create2D(TEXT("T12Depth"), TestSize, TestSize, PF_DepthStencil)
			.SetFlags(ETextureCreateFlags::DepthStencilTargetable | ETextureCreateFlags::ShaderResource).SetClearValue(FClearValueBinding::DepthZero).SetInitialState(ERHIAccess::DSVWrite);
		FTextureRHIRef Depth = RHICmdList.CreateTexture(DepthDesc);
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store, Depth, EDepthStencilTargetActions::ClearDepthStencil_StoreDepthStencil);
		RHICmdList.BeginRenderPass(Pass, TEXT("T12"));
		SetColorPipeline(RHICmdList, Target, CM_None, true);
		RHICmdList.SetStreamSource(0, VB, 0);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(1, 1, 1, 1));
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
		RHICmdList.Transition(FRHITransitionInfo(Depth, ERHIAccess::DSVWrite, ERHIAccess::SRVGraphics));
		FTextureRHIRef Shown = MakeTarget(RHICmdList, TEXT("T12Shown"));
		DrawTextured(RHICmdList, Shown, Depth, TStaticSamplerState<SF_Point>::GetRHI());
		const TArray<FColor> Pixels = Read(RHICmdList, Shown);
		const FColor Center = At(Pixels, 128, 128), Corner = At(Pixels, 5, 5);
		Report(TEXT("T12-depth-sample"), FMath::Abs(int32(Center.R) - 191) <= 3 && Corner.R == 0,
			FString::Printf(TEXT("center %s corner %s"), *ColorText(Center), *ColorText(Corner)));
		SaveImage(TEXT("T12"), Pixels, TestSize, TestSize);
	}

	void T5Texture(FRHICommandListImmediate& RHICmdList)
	{
		FTextureRHIRef Checker = MakeChecker(RHICmdList, 4);
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T5"));
		DrawTextured(RHICmdList, Target, Checker, TStaticSamplerState<SF_Point>::GetRHI());
		TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor Cell00 = At(Pixels, 32, 32), Cell10 = At(Pixels, 96, 32);
		const bool bPoint = Near(Cell00, FColor(255, 0, 255, 255)) && Near(Cell10, FColor(255, 255, 255, 255));
		SaveImage(TEXT("T5"), Pixels, TestSize, TestSize);
		DrawTextured(RHICmdList, Target, Checker, TStaticSamplerState<SF_Bilinear>::GetRHI());
		Pixels = Read(RHICmdList, Target);
		const FColor Edge = At(Pixels, 64, 32); // between two cells: green blends to about half
		const bool bLinear = Edge.G > 60 && Edge.G < 200;
		Report(TEXT("T5-texture"), bPoint && bLinear, FString::Printf(TEXT("point %s %s linear edge %s"), *ColorText(Cell00), *ColorText(Cell10), *ColorText(Edge)));
	}

	void T6Uniforms(FRHICommandListImmediate& RHICmdList)
	{
		const FVector3f Vertices[6] = { FVector3f(-1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, 1, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T6"));
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T6"));
		SetColorPipeline(RHICmdList, Target);
		RHICmdList.SetStreamSource(0, VB, 0);
		const FLinearColor Colors[4] = { FLinearColor(1, 0, 0, 1), FLinearColor(0, 1, 0, 1), FLinearColor(0, 0, 1, 1), FLinearColor(1, 1, 0, 1) };
		const FVector2f Offsets[4] = { FVector2f(-0.5f, 0.5f), FVector2f(0.5f, 0.5f), FVector2f(-0.5f, -0.5f), FVector2f(0.5f, -0.5f) };
		for (int32 Index = 0; Index < 4; ++Index)
		{
			SetGlobals(RHICmdList, FVector4f(Offsets[Index].X, Offsets[Index].Y, 0, 0.5f), Colors[Index]);
			RHICmdList.DrawPrimitive(0, 2, 1);
		}
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor TL = At(Pixels, 64, 64), TR = At(Pixels, 192, 64), BL = At(Pixels, 64, 192), BR = At(Pixels, 192, 192);
		Report(TEXT("T6-uniforms"), Near(TL, FColor(255, 0, 0, 255)) && Near(TR, FColor(0, 255, 0, 255)) && Near(BL, FColor(0, 0, 255, 255)) && Near(BR, FColor(255, 255, 0, 255)),
			FString::Printf(TEXT("%s %s %s %s"), *ColorText(TL), *ColorText(TR), *ColorText(BL), *ColorText(BR)));
		SaveImage(TEXT("T6"), Pixels, TestSize, TestSize);
	}

	void T7Compute(FRHICommandListImmediate& RHICmdList)
	{
		constexpr uint32 Count = 1000;
		const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("ComputeOut"), Count)
			.AddUsage(BUF_UnorderedAccess | BUF_ShaderResource).SetInitialState(ERHIAccess::UAVCompute);
		FBufferRHIRef Buffer = RHICmdList.CreateBuffer(Desc);
		FUnorderedAccessViewRHIRef UAV = RHICmdList.CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Buffer));
		SetComputePipelineState(RHICmdList, GShaders.Fill.GetReference());
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetUAVParameter(0, UAV);
		RHICmdList.SetBatchedShaderParameters(GShaders.Fill.GetReference(), Parameters);
		RHICmdList.DispatchComputeShader(FMath::DivideAndRoundUp(Count, 64u), 1, 1);
		const uint32* Data = static_cast<const uint32*>(RHICmdList.LockBuffer(Buffer, 0, Count * sizeof(uint32), RLM_ReadOnly));
		bool bOk = Data != nullptr;
		uint32 Bad = 0;
		for (uint32 Index = 0; bOk && Index < Count; ++Index)
		{
			if (Data[Index] != Index * 3 + 7) { bOk = false; Bad = Index; }
		}
		const uint32 Last = Data ? Data[Count - 1] : 0;
		RHICmdList.UnlockBuffer(Buffer);
		Report(TEXT("T7-compute"), bOk, FString::Printf(TEXT("last=%u first_bad=%u"), Last, Bad));
	}

	void T8Copies(FRHICommandListImmediate& RHICmdList)
	{
		// RHICopyTexture of a region, then RHIUpdateTexture2D with a row pitch that is not 256-aligned
		FTextureRHIRef Checker = MakeChecker(RHICmdList, 8);
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("T8Copy"), 16, 16, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::CopyDest);
		FTextureRHIRef Dest = RHICmdList.CreateTexture(Desc);
		FRHICopyTextureInfo Copy;
		Copy.Size = FIntVector(4, 4, 1);
		Copy.SourcePosition = FIntVector(1, 0, 0);
		Copy.DestPosition = FIntVector(8, 8, 0);
		RHICmdList.CopyTexture(Checker, Dest, Copy);
		const uint32 Pitch = 3 * 4 + 5; // 17 bytes per row
		TArray<uint8> Rows; Rows.SetNumZeroed(Pitch * 3);
		for (int32 Y = 0; Y < 3; ++Y) { for (int32 X = 0; X < 3; ++X) { uint8* P = Rows.GetData() + Y * Pitch + X * 4; P[0] = 10; P[1] = 200; P[2] = 30; P[3] = 255; } }
		RHICmdList.UpdateTexture2D(Dest, 0, FUpdateTextureRegion2D(0, 0, 0, 0, 3, 3), Pitch, Rows.GetData());
		TArray<FColor> Pixels;
		RHICmdList.ReadSurfaceData(Dest, FIntRect(0, 0, 16, 16), Pixels, FReadSurfaceDataFlags());
		const FColor Copied = Pixels.IsValidIndex(8 * 16 + 8) ? Pixels[8 * 16 + 8] : FColor();
		const FColor Updated = Pixels.IsValidIndex(2 * 16 + 2) ? Pixels[2 * 16 + 2] : FColor();
		// Source texel (1,0) of the checker is white
		Report(TEXT("T8-copies"), Near(Copied, FColor(255, 255, 255, 255)) && Near(Updated, FColor(10, 200, 30, 255)), FString::Printf(TEXT("copied %s updated %s"), *ColorText(Copied), *ColorText(Updated)));
	}

	void T9Msaa(FRHICommandListImmediate& RHICmdList)
	{
		FTextureRHIRef Msaa = MakeTarget(RHICmdList, TEXT("T9Msaa"), PF_R8G8B8A8, FLinearColor::Black, 4);
		const FRHITextureCreateDesc ResolveDesc = FRHITextureCreateDesc::Create2D(TEXT("T9Resolve"), TestSize, TestSize, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::ResolveTargetable | ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::ResolveDst);
		FTextureRHIRef Resolve = RHICmdList.CreateTexture(ResolveDesc);
		const FVector3f Vertices[3] = { FVector3f(-0.5f, -0.5f, 0.5f), FVector3f(0.0f, 0.5f, 0.5f), FVector3f(0.5f, -0.5f, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FRHIRenderPassInfo Pass(Msaa, ERenderTargetActions::Clear_Resolve, Resolve);
		RHICmdList.BeginRenderPass(Pass, TEXT("T9"));
		SetColorPipeline(RHICmdList, Msaa);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(1, 1, 1, 1));
		RHICmdList.SetStreamSource(0, VB, 0);
		RHICmdList.DrawPrimitive(0, 1, 1);
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Resolve);
		int32 Partial = 0;
		for (const FColor& C : Pixels) { Partial += (C.R > 20 && C.R < 235) ? 1 : 0; }
		const FColor Center = At(Pixels, 128, 128);
		Report(TEXT("T9-msaa"), Near(Center, FColor(255, 255, 255, 255)) && Partial > 50, FString::Printf(TEXT("center %s edge pixels %d"), *ColorText(Center), Partial));
		SaveImage(TEXT("T9"), Pixels, TestSize, TestSize);
	}

	void T10Draws(FRHICommandListImmediate& RHICmdList)
	{
		const FVector3f Vertices[6] = { FVector3f(-1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, 1, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T10"));
		const double Start = FPlatformTime::Seconds();
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T10"));
		SetColorPipeline(RHICmdList, Target);
		RHICmdList.SetStreamSource(0, VB, 0);
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			const int32 X = Index % 40, Y = Index / 40;
			const float CellSize = 2.0f / 40.0f;
			SetGlobals(RHICmdList, FVector4f(-1.0f + CellSize * (X + 0.5f), 1.0f - CellSize * (Y + 0.5f), 0, CellSize * 0.4f), FLinearColor(float(X) / 39.0f, float(Y) / 24.0f, 1, 1));
			RHICmdList.DrawPrimitive(0, 2, 1);
		}
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const double Seconds = FPlatformTime::Seconds() - Start;
		// Cell (0,0) is blue, cell (39,24) is white
		const FColor First = At(Pixels, 3, 3), Last = At(Pixels, int32(TestSize * (39.5f / 40.0f)), int32(TestSize * (24.5f / 40.0f)));
		Report(TEXT("T10-draws"), Near(First, FColor(0, 0, 255, 255), 4) && Near(Last, FColor(255, 255, 255, 255), 4), FString::Printf(TEXT("1000 draws %.1f ms first %s last %s"), Seconds * 1000.0, *ColorText(First), *ColorText(Last)));
		SaveImage(TEXT("T10"), Pixels, TestSize, TestSize);
	}

	void T11BC1(FRHICommandListImmediate& RHICmdList)
	{
		if (!GPixelFormats[PF_DXT1].Supported)
		{
			Report(TEXT("T11-bc1"), true, TEXT("skipped: no texture-compression-bc"));
			return;
		}
		// 8x8 BC1: four blocks, color0 red (565 0xF800), color1 blue (0x001F), all indices 0 -> red
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("BC1"), 8, 8, PF_DXT1)
			.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask).SetInitActionInitializer();
		FRHITextureInitializer Initializer = RHICmdList.CreateTextureInitializer(Desc);
		FRHITextureSubresourceInitializer Mip = Initializer.GetTexture2DSubresource(0);
		const uint8 Block[8] = { 0x00, 0xF8, 0x1F, 0x00, 0, 0, 0, 0 };
		for (int32 Index = 0; Index < 4; ++Index) { FMemory::Memcpy(static_cast<uint8*>(Mip.Data) + Index * 8, Block, 8); }
		FTextureRHIRef BC1 = Initializer.Finalize();
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T11"));
		DrawTextured(RHICmdList, Target, BC1, TStaticSamplerState<SF_Point>::GetRHI());
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor C = At(Pixels, 128, 128);
		Report(TEXT("T11-bc1"), Near(C, FColor(255, 0, 0, 255), 4), ColorText(C));
	}

	// T13 (the GPU Scene test): UE 6.0 makes GPU Scene mandatory. Its two patterns: a compute scatter
	// upload (an upload buffer of (index, value) pairs written into the scene buffer by a compute shader) and an instanced
	// draw whose vertex shader reads per-instance data from a read-only storage buffer by instance index.
	const char* CSScatter = R"WGSL(
struct Update { Index : u32, Pad0 : u32, Pad1 : u32, Pad2 : u32, Offset : vec4f, Color : vec4f };
@group(0) @binding(0) var<storage, read> Updates : array<Update>;
@group(0) @binding(1) var<storage, read_write> Scene : array<vec4f>;
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) Id : vec3u) {
	if (Id.x < arrayLength(&Updates)) {
		let U = Updates[Id.x];
		Scene[U.Index * 2u] = U.Offset;
		Scene[U.Index * 2u + 1u] = U.Color;
	}
})WGSL";

	const char* VSInstanced = R"WGSL(
@group(0) @binding(0) var<storage, read> Scene : array<vec4f>;
struct Out { @builtin(position) Pos : vec4f, @location(0) Color : vec4f };
@vertex fn main(@location(0) P : vec3f, @builtin(instance_index) Instance : u32) -> Out {
	let Offset = Scene[Instance * 2u];
	var O : Out;
	O.Pos = vec4f(P.xy * Offset.w + Offset.xy, P.z, 1.0);
	O.Color = Scene[Instance * 2u + 1u];
	return O;
})WGSL";

	void T13GPUScene(FRHICommandListImmediate& RHICmdList)
	{
		FComputeShaderRHIRef Scatter = MakeShader<FComputeShaderRHIRef>(EWebGPUShaderStage::Compute, CSScatter, { StorageReadBinding(0, 0, 0), StorageBinding(0, 1, 0) });
		TArray<FWebGPUVertexInput> PositionInput;
		PositionInput.Add({ 0, 0, 3, 0 });
		FVertexShaderRHIRef Instanced = MakeShader<FVertexShaderRHIRef>(EWebGPUShaderStage::Vertex, VSInstanced, { StorageReadBinding(0, 0, 0) }, PositionInput);

		// The scene buffer: 4 instances of (offset, color), filled by the scatter from an upload buffer written in reverse order
		constexpr uint32 Instances = 4;
		const FRHIBufferCreateDesc SceneDesc = FRHIBufferCreateDesc::CreateStructured<FVector4f>(TEXT("T13Scene"), Instances * 2)
			.AddUsage(BUF_UnorderedAccess | BUF_ShaderResource).SetInitialState(ERHIAccess::UAVCompute);
		FBufferRHIRef Scene = RHICmdList.CreateBuffer(SceneDesc);
		struct FUpdate { uint32 Index, Pad[3]; FVector4f Offset; FLinearColor Color; };
		const FLinearColor Colors[4] = { FLinearColor(1, 0, 0, 1), FLinearColor(0, 1, 0, 1), FLinearColor(0, 0, 1, 1), FLinearColor(1, 1, 0, 1) };
		const FVector2f Offsets[4] = { FVector2f(-0.5f, 0.5f), FVector2f(0.5f, 0.5f), FVector2f(-0.5f, -0.5f), FVector2f(0.5f, -0.5f) };
		TArray<FUpdate> Updates;
		for (int32 Index = Instances - 1; Index >= 0; --Index)
		{
			Updates.Add({ uint32(Index), { 0, 0, 0 }, FVector4f(Offsets[Index].X, Offsets[Index].Y, 0, 0.5f), Colors[Index] });
		}
		const FRHIBufferCreateDesc UploadDesc = FRHIBufferCreateDesc::CreateStructured<FUpdate>(TEXT("T13Upload"), Updates.Num())
			.AddUsage(BUF_ShaderResource | BUF_Volatile).SetInitialState(ERHIAccess::SRVCompute);
		FBufferRHIRef Upload = RHICmdList.CreateBuffer(UploadDesc);
		void* Mapped = RHICmdList.LockBuffer(Upload, 0, Updates.Num() * sizeof(FUpdate), RLM_WriteOnly);
		FMemory::Memcpy(Mapped, Updates.GetData(), Updates.Num() * sizeof(FUpdate));
		RHICmdList.UnlockBuffer(Upload);

		FShaderResourceViewRHIRef UploadSRV = RHICmdList.CreateShaderResourceView(Upload, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Upload));
		FUnorderedAccessViewRHIRef SceneUAV = RHICmdList.CreateUnorderedAccessView(Scene, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Scene));
		SetComputePipelineState(RHICmdList, Scatter.GetReference());
		FRHIBatchedShaderParameters& CSParameters = RHICmdList.GetScratchShaderParameters();
		CSParameters.SetShaderResourceViewParameter(0, UploadSRV);
		CSParameters.SetUAVParameter(0, SceneUAV);
		RHICmdList.SetBatchedShaderParameters(Scatter.GetReference(), CSParameters);
		RHICmdList.DispatchComputeShader(1, 1, 1);
		RHICmdList.Transition(FRHITransitionInfo(Scene, ERHIAccess::UAVCompute, ERHIAccess::SRVGraphics));

		// One instanced draw of the quad, placed and coloured by the vertex shader's storage reads
		const FVector3f Vertices[6] = { FVector3f(-1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, 1, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		FShaderResourceViewRHIRef SceneSRV = RHICmdList.CreateShaderResourceView(Scene, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Scene));
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T13"));
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T13"));
		FGraphicsPipelineStateInitializer Init;
		RHICmdList.ApplyCachedRenderTargets(Init);
		Init.BoundShaderState.VertexDeclarationRHI = GShaders.Float3;
		Init.BoundShaderState.VertexShaderRHI = Instanced;
		Init.BoundShaderState.PixelShaderRHI = GShaders.Color;
		Init.BlendState = TStaticBlendState<>::GetRHI();
		Init.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
		Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Init.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Init, 0);
		FRHIBatchedShaderParameters& VSParameters = RHICmdList.GetScratchShaderParameters();
		VSParameters.SetShaderResourceViewParameter(0, SceneSRV);
		RHICmdList.SetBatchedShaderParameters(Instanced.GetReference(), VSParameters);
		RHICmdList.SetStreamSource(0, VB, 0);
		RHICmdList.DrawPrimitive(0, 2, Instances);
		RHICmdList.EndRenderPass();
		const TArray<FColor> Pixels = Read(RHICmdList, Target);
		const FColor TL = At(Pixels, 64, 64), TR = At(Pixels, 192, 64), BL = At(Pixels, 64, 192), BR = At(Pixels, 192, 192);
		Report(TEXT("T13-gpuscene"), Near(TL, FColor(255, 0, 0, 255)) && Near(TR, FColor(0, 255, 0, 255)) && Near(BL, FColor(0, 0, 255, 255)) && Near(BR, FColor(255, 255, 0, 255)),
			FString::Printf(TEXT("%s %s %s %s"), *ColorText(TL), *ColorText(TR), *ColorText(BL), *ColorText(BR)));
		SaveImage(TEXT("T13"), Pixels, TestSize, TestSize);
	}

	// T14: a large game's mobile deferred GBuffer without framebuffer fetch: four colour targets in one pass (scene colour
	// FloatRGBA, GBufferA A2B10G10R10, GBufferB and GBufferC RGBA8, C as sRGB), 32 bytes per sample in WebGPU's accounting
	const char* PSGBuffer = R"WGSL(
struct GBuffer { @location(0) SceneColor : vec4f, @location(1) A : vec4f, @location(2) B : vec4f, @location(3) C : vec4f };
@fragment fn main(@location(0) Color : vec4f) -> GBuffer {
	var O : GBuffer;
	O.SceneColor = vec4f(2.0, 0.5, 0.25, 1.0);
	O.A = vec4f(0.5, 0.5, 1.0, 0.0);
	O.B = vec4f(0.0, 1.0, 0.0, 1.0);
	O.C = Color;
	return O;
})WGSL";

	void T14GBuffer(FRHICommandListImmediate& RHICmdList)
	{
		FPixelShaderRHIRef GBufferPS = MakeShader<FPixelShaderRHIRef>(EWebGPUShaderStage::Pixel, PSGBuffer);
		FTextureRHIRef SceneColor = MakeTarget(RHICmdList, TEXT("T14SceneColor"), PF_FloatRGBA);
		FTextureRHIRef GBufferA = MakeTarget(RHICmdList, TEXT("T14GBufferA"), PF_A2B10G10R10);
		FTextureRHIRef GBufferB = MakeTarget(RHICmdList, TEXT("T14GBufferB"), PF_R8G8B8A8);
		const FRHITextureCreateDesc CDesc = FRHITextureCreateDesc::Create2D(TEXT("T14GBufferC"), TestSize, TestSize, PF_R8G8B8A8)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::SRGB)
			.SetClearValue(FClearValueBinding(FLinearColor::Black)).SetInitialState(ERHIAccess::RTV);
		FTextureRHIRef GBufferC = RHICmdList.CreateTexture(CDesc);
		FRHITexture* Targets[4] = { SceneColor, GBufferA, GBufferB, GBufferC };
		FRHIRenderPassInfo Pass(4, Targets, ERenderTargetActions::Clear_Store);
		const FVector3f Vertices[6] = { FVector3f(-1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(1, -1, 0.5f), FVector3f(-1, 1, 0.5f), FVector3f(1, 1, 0.5f) };
		FBufferRHIRef VB = MakeVertices(RHICmdList, Vertices);
		RHICmdList.BeginRenderPass(Pass, TEXT("T14"));
		FGraphicsPipelineStateInitializer Init;
		RHICmdList.ApplyCachedRenderTargets(Init);
		Init.BoundShaderState.VertexDeclarationRHI = GShaders.Float3;
		Init.BoundShaderState.VertexShaderRHI = GShaders.Positions;
		Init.BoundShaderState.PixelShaderRHI = GBufferPS;
		Init.BlendState = TStaticBlendState<>::GetRHI();
		Init.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
		Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Init.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Init, 0);
		SetGlobals(RHICmdList, FVector4f(0, 0, 0, 1), FLinearColor(1, 0, 1, 1));
		RHICmdList.SetStreamSource(0, VB, 0);
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
		const TArray<FColor> B = Read(RHICmdList, GBufferB);
		const TArray<FColor> C = Read(RHICmdList, GBufferC);
		const FColor BC = At(B, 128, 128), CC = At(C, 128, 128);
		Report(TEXT("T14-gbuffer-mrt"), Near(BC, FColor(0, 255, 0, 255)) && Near(CC, FColor(255, 0, 255, 255)),
			FString::Printf(TEXT("GBufferB %s GBufferC %s"), *ColorText(BC), *ColorText(CC)));
	}

	void PresentTriangle(FRHICommandListImmediate& RHICmdList)
	{
#if PLATFORM_WASM
		FViewportRHIRef Viewport = RHICreateViewport(nullptr, 512, 512, false, PF_B8G8R8A8);
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			RHICmdList.BeginDrawingViewport(Viewport, nullptr);
			FTextureRHIRef BackBuffer = RHIGetViewportBackBuffer(Viewport);
			DrawTriangle(RHICmdList, BackBuffer);
			RHICmdList.EndDrawingViewport(Viewport, true, false);
		}
		FPlatformMisc::LocalPrint(TEXT("HARNESS SHOT canvas-triangle"));
		FPlatformProcess::Sleep(1.0f);
#endif
	}

	/** A texture of Format (1 or 4 bytes per texel), Width x Height, texel bytes (X * 7 + Y * 13 + Channel * 51) & 255 */
	FTextureRHIRef T16MakeTexture(FRHICommandListImmediate& RHICmdList, const TCHAR* Name, EPixelFormat Format, uint32 Width, uint32 Height, ETextureCreateFlags Flags)
	{
		const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
		const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(Name, Width, Height, Format)
			.SetFlags(Flags).SetInitialState(ERHIAccess::CopyDest);
		FTextureRHIRef Texture = RHICmdList.CreateTexture(Desc);
		if (EnumHasAnyFlags(Flags, ETextureCreateFlags::ShaderResource))
		{
			TArray<uint8> Bytes;
			Bytes.SetNumUninitialized(Width * Height * BlockBytes);
			for (uint32 Y = 0; Y < Height; ++Y)
			{
				for (uint32 X = 0; X < Width * BlockBytes; ++X)
				{
					Bytes[Y * Width * BlockBytes + X] = uint8(((X / BlockBytes) * 7 + Y * 13 + (X % BlockBytes) * 51) & 255);
				}
			}
			RHICmdList.UpdateTexture2D(Texture, 0, FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height), Width * BlockBytes, Bytes.GetData());
		}
		return Texture;
	}

	/**
	 * Readbacks with their content checked against known bytes, through each way the RHI reads a mapped copy:
	 * a staging buffer copied from a 16-byte offset (read whole into the staging buffer's memory), a read-only lock at an
	 * offset that is not 4-byte aligned (the lock hands out bytes inside its aligned read), ReadSurfaceData of a 1101-texel
	 * wide RGBA8 texture (4404-byte rows of a 4608-byte pitch, read row by row), of an A8 one (stored as RGBA8: converted
	 * through the chunked path) and of a G8 one (1101-byte rows, not a multiple of 4: copied through the chunked path), and the
	 * same three textures copied into CPU-readback textures and mapped (the copy's callback); and a non-zero UAV clear of a
	 * 1101-texel RGBA8 texture read back (the pattern buffer filled in one run)
	 */
	void T16Readbacks(FRHICommandListImmediate& RHICmdList)
	{
		constexpr uint32 Count = 64;
		TResourceArray<uint32> Words;
		Words.SetNumUninitialized(Count);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			Words[Index] = 0x01000193u * (Index + 1) ^ 0x5A5A5A5Au;
		}
		const TArray<uint8> Known(reinterpret_cast<const uint8*>(Words.GetData()), Count * 4);
		const FRHIBufferCreateDesc BufferDesc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T16Buffer"), Count)
			.AddUsage(BUF_ShaderResource).SetInitialState(ERHIAccess::SRVCompute).SetInitActionResourceArray(&Words);
		FBufferRHIRef Buffer = RHICmdList.CreateBuffer(BufferDesc);

		// staging buffer: bytes 16 to 144 of the buffer
		FStagingBufferRHIRef Staging = RHICreateStagingBuffer();
		RHICmdList.CopyToStagingBuffer(Buffer, Staging, 16, 128);
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		const uint8* Staged = static_cast<const uint8*>(RHICmdList.LockStagingBuffer(Staging, nullptr, 0, 128));
		const bool bStaging = Staged && FMemory::Memcmp(Staged, Known.GetData() + 16, 128) == 0;
		RHICmdList.UnlockStagingBuffer(Staging);

		// read-only lock: bytes 6 to 27
		const uint8* Locked = static_cast<const uint8*>(RHICmdList.LockBuffer(Buffer, 6, 21, RLM_ReadOnly));
		const bool bLock = Locked && FMemory::Memcmp(Locked, Known.GetData() + 6, 21) == 0;
		RHICmdList.UnlockBuffer(Buffer);

		constexpr uint32 Width = 1101, Height = 6;
		auto Expected = [](uint32 X, uint32 Y, uint32 Channel) { return uint8((X * 7 + Y * 13 + Channel * 51) & 255); };
		uint32 SurfaceBad[3] = { 0, 0, 0 }, MappedBad[3] = { 0, 0, 0 };
		const EPixelFormat Formats[3] = { PF_R8G8B8A8, PF_A8, PF_G8 };
		for (int32 Which = 0; Which < 3; ++Which)
		{
			const EPixelFormat Format = Formats[Which];
			const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
			FTextureRHIRef Source = T16MakeTexture(RHICmdList, TEXT("T16Source"), Format, Width, Height, ETextureCreateFlags::ShaderResource);
			TArray<FColor> Pixels;
			RHICmdList.ReadSurfaceData(Source, FIntRect(0, 0, Width, Height), Pixels, FReadSurfaceDataFlags());
			for (uint32 Y = 0; Y < Height; ++Y)
			{
				for (uint32 X = 0; X < Width; ++X)
				{
					const FColor Got = Pixels.IsValidIndex(Y * Width + X) ? Pixels[Y * Width + X] : FColor(1, 2, 3, 4);
					// RGBA8 reads back as its four channels; a 1-byte format as gray with alpha 255
					const FColor Want = BlockBytes == 4 ? FColor(Expected(X, Y, 0), Expected(X, Y, 1), Expected(X, Y, 2), Expected(X, Y, 3))
						: FColor(Expected(X, Y, 0), Expected(X, Y, 0), Expected(X, Y, 0), 255);
					SurfaceBad[Which] += Got != Want ? 1 : 0;
				}
			}
			FTextureRHIRef Readback = T16MakeTexture(RHICmdList, TEXT("T16Readback"), Format, Width, Height, ETextureCreateFlags::CPUReadback);
			FRHICopyTextureInfo Copy;
			Copy.Size = FIntVector(Width, Height, 1);
			RHICmdList.CopyTexture(Source, Readback, Copy);
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			void* Data = nullptr;
			int32 MappedWidth = 0, MappedHeight = 0;
			RHICmdList.MapStagingSurface(Readback, Data, MappedWidth, MappedHeight);
			const uint8* Bytes = static_cast<const uint8*>(Data);
			for (uint32 Y = 0; Y < Height; ++Y)
			{
				for (uint32 X = 0; X < Width * BlockBytes; ++X)
				{
					MappedBad[Which] += !Bytes || Bytes[Y * Width * BlockBytes + X] != Expected(X / BlockBytes, Y, X % BlockBytes) ? 1 : 0;
				}
			}
			RHICmdList.UnmapStagingSurface(Readback);
		}
		// a non-zero UAV clear of the same width (its rows are written from the pattern image in one run, padding included)
		uint32 ClearBad = 0;
		{
			const FRHITextureCreateDesc ClearDesc = FRHITextureCreateDesc::Create2D(TEXT("T16Clear"), Width, Height, PF_R8G8B8A8)
				.SetFlags(ETextureCreateFlags::UAV | ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::UAVCompute);
			FTextureRHIRef Cleared = RHICmdList.CreateTexture(ClearDesc);
			FUnorderedAccessViewRHIRef UAV = RHICmdList.CreateUnorderedAccessView(Cleared, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(Cleared));
			RHICmdList.ClearUAVFloat(UAV, FVector4f(0.2f, 0.4f, 0.6f, 0.8f));
			RHICmdList.Transition(FRHITransitionInfo(Cleared, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));
			TArray<FColor> Pixels;
			RHICmdList.ReadSurfaceData(Cleared, FIntRect(0, 0, Width, Height), Pixels, FReadSurfaceDataFlags());
			for (uint32 At = 0; At < Width * Height; ++At)
			{
				ClearBad += !Pixels.IsValidIndex(int32(At)) || !Near(Pixels[At], FColor(51, 102, 153, 204), 1) ? 1 : 0;
			}
		}
		Report(TEXT("T16-readbacks"), bStaging && bLock && SurfaceBad[0] == 0 && SurfaceBad[1] == 0 && SurfaceBad[2] == 0 && MappedBad[0] == 0
			&& MappedBad[1] == 0 && MappedBad[2] == 0 && ClearBad == 0,
			FString::Printf(TEXT("staging_at_16=%d lock_at_6=%d surface_rgba8_bad=%u surface_a8_bad=%u surface_g8_bad=%u mapped_rgba8_bad=%u mapped_a8_bad=%u mapped_g8_bad=%u clear_rgba8_bad=%u"),
				bStaging, bLock, SurfaceBad[0], SurfaceBad[1], SurfaceBad[2], MappedBad[0], MappedBad[1], MappedBad[2], ClearBad));
	}

	// ------------------------------------------------------------------------------------------------------------------
	// T19: typed views of an 8- or 16-bit format bind an expanded copy (one 32-bit word per element) next to the buffer's
	// packed bytes. Each leg clears a buffer through a 32-bit view and writes it through a narrow one, then reads the packed
	// bytes back (staging copy): the clear and the narrow writes on either side of it must all survive. Natively and on the web.

	/** A compute shader that writes Value to the elements First to First + Count of its storage binding (a typed UAV) */
	FComputeShaderRHIRef T19WriteShader(uint32 First, uint32 Count, uint32 Value)
	{
		const FAnsiString Wgsl = FAnsiString::Printf(R"WGSL(
@group(0) @binding(0) var<storage, read_write> Data : array<u32>;
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) Id : vec3u) {
	if (Id.x < %uu) { Data[Id.x + %uu] = %uu; }
})WGSL", Count, First, Value);
		return MakeShader<FComputeShaderRHIRef>(EWebGPUShaderStage::Compute, *Wgsl, { StorageBinding(0, 0, 0) });
	}

	/** A pixel shader that writes Value to the element (x mod Count) of its storage binding (a typed UAV), for every pixel */
	FPixelShaderRHIRef T19PixelWriteShader(uint32 Count, uint32 Value)
	{
		const FAnsiString Wgsl = FAnsiString::Printf(R"WGSL(
@group(1) @binding(0) var<storage, read_write> Data : array<u32>;
@fragment fn main(@builtin(position) Pos : vec4f) -> @location(0) vec4f {
	Data[u32(Pos.x) %% %uu] = %uu;
	return vec4f(0.0, 0.0, 0.0, 1.0);
})WGSL", Count, Value);
		return MakeShader<FPixelShaderRHIRef>(EWebGPUShaderStage::Pixel, *Wgsl, { StorageBinding(1, 0, 0) });
	}

	const char* CST19CopyOut = R"WGSL(
@group(0) @binding(0) var<storage, read> Source : array<u32>;
@group(0) @binding(1) var<storage, read_write> Out : array<u32>;
@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) Id : vec3u) {
	if (Id.x < arrayLength(&Out) && Id.x < arrayLength(&Source)) { Out[Id.x] = Source[Id.x]; }
})WGSL";

	void T19Dispatch(FRHICommandListImmediate& RHICmdList, FRHIComputeShader* Shader, FRHIUnorderedAccessView* UAV, uint32 Threads)
	{
		SetComputePipelineState(RHICmdList, Shader);
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetUAVParameter(0, UAV);
		RHICmdList.SetBatchedShaderParameters(Shader, Parameters);
		RHICmdList.DispatchComputeShader(FMath::DivideAndRoundUp(Threads, 64u), 1, 1);
	}

	/** A full-target draw whose pixel shader writes the UAV */
	void T19Draw(FRHICommandListImmediate& RHICmdList, FRHIPixelShader* Shader, FRHIUnorderedAccessView* UAV)
	{
		FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T19"));
		FRHIRenderPassInfo Pass(Target, ERenderTargetActions::Clear_Store);
		RHICmdList.BeginRenderPass(Pass, TEXT("T19"));
		FGraphicsPipelineStateInitializer Init;
		RHICmdList.ApplyCachedRenderTargets(Init);
		Init.BoundShaderState.VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(FVertexDeclarationElementList());
		Init.BoundShaderState.VertexShaderRHI = GShaders.Quad;
		Init.BoundShaderState.PixelShaderRHI = Shader;
		Init.BlendState = TStaticBlendState<>::GetRHI();
		Init.RasterizerState = TStaticRasterizerState<>::GetRHI();
		Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
		Init.PrimitiveType = PT_TriangleList;
		SetGraphicsPipelineState(RHICmdList, Init, 0);
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetUAVParameter(0, UAV);
		RHICmdList.SetBatchedShaderParameters(Shader, Parameters);
		RHICmdList.DrawPrimitive(0, 2, 1);
		RHICmdList.EndRenderPass();
	}

	/** The packed bytes of a buffer, through a staging copy */
	TArray<uint8> T19Packed(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Buffer, uint32 Bytes)
	{
		FStagingBufferRHIRef Staging = RHICreateStagingBuffer();
		RHICmdList.CopyToStagingBuffer(Buffer, Staging, 0, Bytes);
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		TArray<uint8> Out;
		Out.SetNumZeroed(Bytes);
		if (const uint8* Staged = static_cast<const uint8*>(RHICmdList.LockStagingBuffer(Staging, nullptr, 0, Bytes)))
		{
			FMemory::Memcpy(Out.GetData(), Staged, Bytes);
		}
		RHICmdList.UnlockStagingBuffer(Staging);
		return Out;
	}

	/** Elements of a narrow typed SRV, each widened to a 32-bit word by a compute shader that reads the view (not the packed bytes) */
	TArray<uint32> T19ViewValues(FRHICommandListImmediate& RHICmdList, FRHIShaderResourceView* SRV, uint32 Elements)
	{
		static FComputeShaderRHIRef CopyOut;
		if (!CopyOut)
		{
			CopyOut = MakeShader<FComputeShaderRHIRef>(EWebGPUShaderStage::Compute, CST19CopyOut, { StorageReadBinding(0, 0, 0), StorageBinding(0, 1, 0) });
		}
		FBufferRHIRef Out = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T19Out"), Elements)
			.AddUsage(BUF_UnorderedAccess | BUF_ShaderResource).SetInitialState(ERHIAccess::UAVCompute));
		FUnorderedAccessViewRHIRef OutUAV = RHICmdList.CreateUnorderedAccessView(Out, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Out));
		SetComputePipelineState(RHICmdList, CopyOut.GetReference());
		FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
		Parameters.SetShaderResourceViewParameter(0, SRV);
		Parameters.SetUAVParameter(0, OutUAV);
		RHICmdList.SetBatchedShaderParameters(CopyOut.GetReference(), Parameters);
		RHICmdList.DispatchComputeShader(FMath::DivideAndRoundUp(Elements, 64u), 1, 1);
		const TArray<uint8> Bytes = T19Packed(RHICmdList, Out, Elements * 4);
		TArray<uint32> Values;
		Values.SetNumZeroed(Elements);
		FMemory::Memcpy(Values.GetData(), Bytes.GetData(), Elements * 4);
		return Values;
	}

	FBufferRHIRef T19Buffer(FRHICommandListImmediate& RHICmdList, const TCHAR* Name, uint32 Bytes)
	{
		return RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateVertex(Name, Bytes)
			.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute));
	}

	FUnorderedAccessViewRHIRef T19TypedUAV(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Buffer, EPixelFormat Format)
	{
		return RHICmdList.CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Format));
	}

	FShaderResourceViewRHIRef T19TypedSRV(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Buffer, EPixelFormat Format)
	{
		return RHICmdList.CreateShaderResourceView(Buffer, FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Format));
	}

	/** The first index in [First, End) whose byte is not Expected, or -1 */
	int32 T19FirstBad(const TArray<uint8>& Bytes, int32 First, int32 End, uint8 Expected)
	{
		for (int32 Index = First; Index < End; ++Index)
		{
			if (Bytes[Index] != Expected)
			{
				return Index;
			}
		}
		return -1;
	}

	void T19TwinCoherence(FRHICommandListImmediate& RHICmdList)
	{
		constexpr uint32 Bytes = 256;
		FString Detail;
		bool bAll = true;
		auto Leg = [&Detail, &bAll](const TCHAR* Name, bool bOk, const FString& What)
		{
			Detail += FString::Printf(TEXT(" %s=%s(%s)"), Name, bOk ? TEXT("ok") : TEXT("bad"), *What);
			bAll &= bOk;
		};

		// clear: an R8 mask whose twin exists (an earlier frame's narrow write) cleared through an R32G32B32A32 view, then half of
		// it written through its R8 view, twice on the same buffer (the instance-culling occlusion mask's sequence after its first
		// frame): the other half keeps the clear
		{
			FBufferRHIRef Mask = T19Buffer(RHICmdList, TEXT("T19Clear"), Bytes);
			FUnorderedAccessViewRHIRef Narrow = T19TypedUAV(RHICmdList, Mask, PF_R8_UINT);
			FUnorderedAccessViewRHIRef Wide = T19TypedUAV(RHICmdList, Mask, PF_R32G32B32A32_UINT);
			T19Dispatch(RHICmdList, T19WriteShader(0, Bytes, 1).GetReference(), Narrow, Bytes);   // the earlier frame: the twin exists
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			RHICmdList.ClearUAVUint(Wide, FUintVector4(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu));
			T19Dispatch(RHICmdList, T19WriteShader(0, Bytes / 2, 5).GetReference(), Narrow, Bytes / 2);
			const TArray<uint8> First = T19Packed(RHICmdList, Mask, Bytes);
			RHICmdList.ClearUAVUint(Wide, FUintVector4(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu));
			T19Dispatch(RHICmdList, T19WriteShader(Bytes / 2, Bytes / 2, 6).GetReference(), Narrow, Bytes / 2);
			const TArray<uint8> Second = T19Packed(RHICmdList, Mask, Bytes);
			const int32 Bad[4] = { T19FirstBad(First, 0, Bytes / 2, 5), T19FirstBad(First, Bytes / 2, Bytes, 0xFF),
				T19FirstBad(Second, 0, Bytes / 2, 0xFF), T19FirstBad(Second, Bytes / 2, Bytes, 6) };
			Leg(TEXT("clear"), Bad[0] < 0 && Bad[1] < 0 && Bad[2] < 0 && Bad[3] < 0, FString::Printf(TEXT("first %02x %02x second %02x %02x"),
				First[0], First[Bytes - 1], Second[0], Second[Bytes - 1]));
		}

		// drawclear: the occlusion mask's frame order: narrow writes in a draw, then a 32-bit clear, then narrow writes of half the
		// elements in a dispatch, with the packed bytes read after each step
		{
			FBufferRHIRef Mask = T19Buffer(RHICmdList, TEXT("T19DrawClear"), Bytes);
			FUnorderedAccessViewRHIRef Narrow = T19TypedUAV(RHICmdList, Mask, PF_R8_UINT);
			FUnorderedAccessViewRHIRef Wide = T19TypedUAV(RHICmdList, Mask, PF_R32G32B32A32_UINT);
			T19Draw(RHICmdList, T19PixelWriteShader(Bytes, 4).GetReference(), Narrow);
			const TArray<uint8> Drawn = T19Packed(RHICmdList, Mask, Bytes);
			RHICmdList.ClearUAVUint(Wide, FUintVector4(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu));
			const TArray<uint8> Cleared = T19Packed(RHICmdList, Mask, Bytes);
			T19Dispatch(RHICmdList, T19WriteShader(0, Bytes / 2, 5).GetReference(), Narrow, Bytes / 2);
			const TArray<uint8> Written = T19Packed(RHICmdList, Mask, Bytes);
			const int32 Bad[4] = { T19FirstBad(Drawn, 0, Bytes, 4), T19FirstBad(Cleared, 0, Bytes, 0xFF),
				T19FirstBad(Written, 0, Bytes / 2, 5), T19FirstBad(Written, Bytes / 2, Bytes, 0xFF) };
			Leg(TEXT("drawclear"), Bad[0] < 0 && Bad[1] < 0 && Bad[2] < 0 && Bad[3] < 0, FString::Printf(TEXT("drawn %02x cleared %02x written %02x %02x"),
				Drawn[0], Cleared[0], Written[0], Written[Bytes - 1]));
		}

		// partialclear: every element written through the narrow view, then narrow writes of the first half in a draw that nothing
		// reads back (they wait to be packed), then a zero clear of the second half through a 32-bit view, then narrow writes of a
		// few cleared elements in a dispatch, then one readback: the first half keeps the draw's value and the cleared half reads 0
		// except where the dispatch wrote
		{
			constexpr uint32 Written = 8, Size = 512;   // the cleared half starts at 256 bytes, the view offset alignment
			FBufferRHIRef Mask = T19Buffer(RHICmdList, TEXT("T19PartialClear"), Size);
			FUnorderedAccessViewRHIRef Narrow = T19TypedUAV(RHICmdList, Mask, PF_R8_UINT);
			FUnorderedAccessViewRHIRef SecondHalf = RHICmdList.CreateUnorderedAccessView(Mask, FRHIViewDesc::CreateBufferUAV()
				.SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32G32B32A32_UINT).SetOffsetInBytes(Size / 2).SetNumElements(Size / 32));
			T19Dispatch(RHICmdList, T19WriteShader(0, Size, 7).GetReference(), Narrow, Size);   // every element 7, packed
			T19Draw(RHICmdList, T19PixelWriteShader(Size, 4).GetReference(), Narrow);   // the first half (the target is 256 wide)
			RHICmdList.ClearUAVUint(SecondHalf, FUintVector4(0u, 0u, 0u, 0u));
			T19Dispatch(RHICmdList, T19WriteShader(Size / 2, Written, 9).GetReference(), Narrow, Written);
			const TArray<uint8> Packed = T19Packed(RHICmdList, Mask, Size);
			const int32 Bad[3] = { T19FirstBad(Packed, 0, Size / 2, 4), T19FirstBad(Packed, Size / 2, Size / 2 + Written, 9),
				T19FirstBad(Packed, Size / 2 + Written, Size, 0) };
			Leg(TEXT("partialclear"), Bad[0] < 0 && Bad[1] < 0 && Bad[2] < 0, FString::Printf(TEXT("first %02x written %02x cleared %02x"),
				Packed[0], Packed[Size / 2], Packed[Size - 1]));
		}

		// skipclear: one target, pipeline and set of bindings for two draws with a 32-bit clear between them; the second draw sets
		// only the pipeline again, so its pixel-shader group can come from the stage skip. Its writes must still be noted and
		// packed (the clear's pack emptied the pending list)
		{
			FBufferRHIRef Mask = T19Buffer(RHICmdList, TEXT("T19SkipClear"), Bytes);
			FUnorderedAccessViewRHIRef Narrow = T19TypedUAV(RHICmdList, Mask, PF_R8_UINT);
			FUnorderedAccessViewRHIRef Wide = T19TypedUAV(RHICmdList, Mask, PF_R32G32B32A32_UINT);
			FPixelShaderRHIRef Writer = T19PixelWriteShader(Bytes, 3);
			FTextureRHIRef Target = MakeTarget(RHICmdList, TEXT("T19Skip"));
			FGraphicsPipelineStateInitializer Init;
			auto Begin = [&](ERenderTargetActions Actions)
			{
				FRHIRenderPassInfo Pass(Target, Actions);
				RHICmdList.BeginRenderPass(Pass, TEXT("T19Skip"));
				RHICmdList.ApplyCachedRenderTargets(Init);
				Init.BoundShaderState.VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(FVertexDeclarationElementList());
				Init.BoundShaderState.VertexShaderRHI = GShaders.Quad;
				Init.BoundShaderState.PixelShaderRHI = Writer.GetReference();
				Init.BlendState = TStaticBlendState<>::GetRHI();
				Init.RasterizerState = TStaticRasterizerState<>::GetRHI();
				Init.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				Init.PrimitiveType = PT_TriangleList;
				SetGraphicsPipelineState(RHICmdList, Init, 0);
			};
			Begin(ERenderTargetActions::Clear_Store);
			FRHIBatchedShaderParameters& Parameters = RHICmdList.GetScratchShaderParameters();
			Parameters.SetUAVParameter(0, Narrow);
			RHICmdList.SetBatchedShaderParameters(Writer.GetReference(), Parameters);
			RHICmdList.DrawPrimitive(0, 2, 1);
			RHICmdList.EndRenderPass();
			RHICmdList.ClearUAVUint(Wide, FUintVector4(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu));
			Begin(ERenderTargetActions::Load_Store);
			RHICmdList.DrawPrimitive(0, 2, 1);
			RHICmdList.EndRenderPass();
			const TArray<uint8> Packed = T19Packed(RHICmdList, Mask, Bytes);
			const int32 Bad = T19FirstBad(Packed, 0, Bytes, 3);
			Leg(TEXT("skipclear"), Bad < 0, FString::Printf(TEXT("packed[0]=%02x first_bad=%d"), Packed[0], Bad));
		}

		// nextframe: a buffer with a narrow view but no twin is cleared through a 32-bit view, then written through a 32-bit
		// view, and the work is submitted; the next narrow read sees the write (the clear makes no twin that the write would miss)
		{
			FBufferRHIRef Buffer = T19Buffer(RHICmdList, TEXT("T19NextFrame"), Bytes);
			FShaderResourceViewRHIRef Narrow = T19TypedSRV(RHICmdList, Buffer, PF_R8_UINT);
			FUnorderedAccessViewRHIRef Wide = T19TypedUAV(RHICmdList, Buffer, PF_R32_UINT);
			RHICmdList.ClearUAVUint(Wide, FUintVector4(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu));
			T19Dispatch(RHICmdList, T19WriteShader(0, Bytes / 4, 0x0B0B0B0Bu).GetReference(), Wide, Bytes / 4);
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			const TArray<uint32> Values = T19ViewValues(RHICmdList, Narrow, Bytes);
			int32 Bad = -1;
			for (int32 Index = 0; Index < int32(Bytes) && Bad < 0; ++Index) { if (Values[Index] != 0x0Bu) { Bad = Index; } }
			Leg(TEXT("nextframe"), Bad < 0, FString::Printf(TEXT("view[0]=%02x first_bad=%d"), Values[0], Bad));
		}

		Report(TEXT("T19-twin-coherence"), bAll, Detail.TrimStart());
	}

	/**
	 * T17 (-FailCreateBufferTest=<case>, not in the default set): one RHI operation in which a buffer mapped at creation cannot
	 * be created, as when the browser cannot allocate its mapping. The program must stop there with an out-of-memory error that
	 * names the size this test prints, and record nothing with the missing buffer: the test's line after the operation is never
	 * reached. Cases, each with its own size:
	 * - write: a 1004-byte unlock written in the command buffer's order (WebGPUCreateBufferWithData, 1004 bytes);
	 * - bufferclear: a non-zero UAV clear of a 1 MiB buffer (WebGPUCreateBufferWithPattern, 1048576 bytes);
	 * - textureclear: a non-zero UAV clear of a 100x7 RGBA8 texture (the pattern helper by rows: 512 x 7 = 3584 bytes);
	 * - twinclear: a non-zero UAV clear of a 4000-byte R8_UINT buffer, through its expanded twin: the twin's expand parameters
	 *   (WebGPUCreateBufferWithData, 32 bytes) are the first create, the twin's pattern (16000 bytes) the second, the pack
	 *   parameters (64 bytes) the third.
	 * The failure comes from r.WebGPU.Test.FailMappedCreate, set to -FailCreateBufferNth=<n> (default 1) right before the
	 * operation, natively and on the web; or, with -FailCreateBufferVia=page, from the page's own createBuffer, which
	 * Build/Tools/web/fault_createbuffer.js makes throw the browser's RangeError for the size in the page's query
	 */
	void T17FailCreateBuffer(FRHICommandListImmediate& RHICmdList, const FString& Case)
	{
		int32 Nth = 1;
		FParse::Value(FCommandLine::Get(), TEXT("FailCreateBufferNth="), Nth);
		FString Via = TEXT("cvar");
		FParse::Value(FCommandLine::Get(), TEXT("FailCreateBufferVia="), Via);
		if (Via != TEXT("cvar") && Via != TEXT("page"))
		{
			Report(TEXT("T17-fail-create-buffer"), false, FString::Printf(TEXT("case=%s: -FailCreateBufferVia must be cvar or page (got %s)"), *Case, *Via));
			return;
		}
		const bool bViaCVar = Via == TEXT("cvar");
		const int32 MaxNth = Case == TEXT("twinclear") ? 3 : 1;   // the mapped-at-creation creates the case's operation makes
		if (Nth < 1 || Nth > MaxNth)
		{
			Report(TEXT("T17-fail-create-buffer"), false, FString::Printf(TEXT("case=%s: -FailCreateBufferNth must be 1 to %d (got %d)"), *Case, MaxNth, Nth));
			return;
		}
		IConsoleVariable* FailCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.WebGPU.Test.FailMappedCreate"));
		if (bViaCVar && !FailCVar)
		{
			Report(TEXT("T17-fail-create-buffer"), false, FString::Printf(TEXT("case=%s no r.WebGPU.Test.FailMappedCreate (Shipping?)"), *Case));
			return;
		}
		const uint32 TwinSizes[3] = { 32, 16000, 64 };
		uint64 Expect = 0;
		TFunction<void()> Operation;
		FBufferRHIRef Buffer;
		FTextureRHIRef Texture;
		FUnorderedAccessViewRHIRef UAV, OpenerUAV;
		if (Case == TEXT("write"))
		{
			constexpr uint32 Words = 251;
			Expect = Words * 4;
			Buffer = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T17Written"), Words)
				.AddUsage(BUF_ShaderResource).SetInitialState(ERHIAccess::SRVCompute));
			FBufferRHIRef Opener = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T17Opener"), 64)
				.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute));
			OpenerUAV = RHICmdList.CreateUnorderedAccessView(Opener, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Opener));
			// a zero clear opens the command buffer (a clearBuffer: nothing mapped), so the unlock is written in its order
			FRHIBuffer* Written = Buffer.GetReference();
			Operation = [&RHICmdList, Written, &OpenerUAV]()
			{
				RHICmdList.ClearUAVUint(OpenerUAV, FUintVector4(0, 0, 0, 0));
				RHICmdList.EnqueueLambda(TEXT("T17Write"), [Written](FRHICommandListBase& InRHICmdList)
				{
					uint32* Fill = static_cast<uint32*>(GDynamicRHI->RHILockBuffer(InRHICmdList, Written, 0, Words * 4, RLM_WriteOnly));
					for (uint32 Word = 0; Fill && Word < Words; ++Word)
					{
						Fill[Word] = 0x5A5A5A5Au;
					}
					GDynamicRHI->RHIUnlockBuffer(InRHICmdList, Written);
				});
			};
		}
		else if (Case == TEXT("bufferclear"))
		{
			constexpr uint32 Words = (1u << 20) / 4;
			Expect = Words * 4;
			Buffer = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T17Cleared"), Words)
				.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute));
			UAV = RHICmdList.CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Buffer));
			Operation = [&RHICmdList, &UAV]() { RHICmdList.ClearUAVUint(UAV, FUintVector4(0x11223344u, 0x11223344u, 0x11223344u, 0x11223344u)); };
		}
		else if (Case == TEXT("textureclear"))
		{
			Expect = 512 * 7;
			Texture = RHICmdList.CreateTexture(FRHITextureCreateDesc::Create2D(TEXT("T17Texture"), 100, 7, PF_R8G8B8A8)
				.SetFlags(ETextureCreateFlags::UAV | ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::UAVCompute));
			UAV = RHICmdList.CreateUnorderedAccessView(Texture, FRHIViewDesc::CreateTextureUAV().SetDimensionFromTexture(Texture));
			Operation = [&RHICmdList, &UAV]() { RHICmdList.ClearUAVFloat(UAV, FVector4f(0.2f, 0.4f, 0.6f, 0.8f)); };
		}
		else if (Case == TEXT("twinclear"))
		{
			Expect = TwinSizes[Nth - 1];
			Buffer = RHICmdList.CreateBuffer(FRHIBufferCreateDesc::CreateVertex(TEXT("T17Narrow"), 4000)
				.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute));
			UAV = RHICmdList.CreateUnorderedAccessView(Buffer, FRHIViewDesc::CreateBufferUAV()
				.SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R8_UINT));
			Operation = [&RHICmdList, &UAV]() { RHICmdList.ClearUAVUint(UAV, FUintVector4(7, 7, 7, 7)); };
		}
		else
		{
			Report(TEXT("T17-fail-create-buffer"), false, FString::Printf(TEXT("unknown case %s"), *Case));
			return;
		}
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		if (bViaCVar)
		{
			FailCVar->Set(Nth, ECVF_SetByCode);
		}
		// the page route's failing create is picked by the page's query alone (its FAULT line names the size)
		const FString Armed = bViaCVar
			? FString::Printf(TEXT("WEBGPUHELLO T17 armed case=%s via=cvar nth=%d expect_bytes=%llu"), *Case, Nth, Expect)
			: FString::Printf(TEXT("WEBGPUHELLO T17 armed case=%s via=page expect_bytes=page-query"), *Case);
		FPlatformMisc::LocalPrint(*Armed);
		UE_LOGF(LogWebGPUHello, Display, "%ls", *Armed);
		GLog->Flush();
		Operation();
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		if (bViaCVar)
		{
			FailCVar->Set(0, ECVF_SetByCode);   // disarmed: the operation is over (the run ends after T17 anyway)
		}
		Report(TEXT("T17-fail-create-buffer"), false, FString::Printf(TEXT("case=%s via=%s: the operation returned"), *Case, *Via));
	}

#if !PLATFORM_WASM
	/**
	 * -DawnMappedCreateProbe (native only, not a test: it prints what this Dawn build does): a buffer mapped at creation of
	 * 1 << 50 bytes, past every adapter's maxBufferSize, created directly on the executor. Prints buffer=0 when Dawn returns no
	 * buffer (the case the RHI stops on), else buffer=1 and whether that buffer has a mapping
	 */
	void DawnMappedCreateProbe()
	{
		constexpr uint64 Bytes = 1ull << 50;
		bool bBuffer = false, bMapping = false;
		GWebGPUExecutor.EnqueueAndWait([&bBuffer, &bMapping]()
		{
			WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
			Desc.size = Bytes;
			Desc.usage = WGPUBufferUsage_CopySrc;
			Desc.mappedAtCreation = true;
			WGPUBuffer Buffer = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
			bBuffer = Buffer != nullptr;
			if (Buffer)
			{
				bMapping = wgpuBufferGetMappedRange(Buffer, 0, 4) != nullptr;
				wgpuBufferUnmap(Buffer);
				wgpuBufferRelease(Buffer);
			}
		});
		const FString Line = FString::Printf(TEXT("WEBGPUHELLO dawn-mapped-create-probe size=%llu buffer=%d mapping=%d"), Bytes, bBuffer, bMapping);
		FPlatformMisc::LocalPrint(*Line);
		UE_LOGF(LogWebGPUHello, Display, "%ls", *Line);
	}
#endif

#if PLATFORM_WASM
	/**
	 * The words of a read-only lock of Buffer that differ from the 0xA5 pattern (Words when the lock returned nothing). With
	 * OutHeapFull, also whether a malloc of the lock's size fails while the lock still holds its memory
	 */
	uint32 T15CountWrongWords(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Buffer, uint32 Words, bool* OutHeapFull = nullptr, uint32* OutLargestKiB = nullptr,
		uint32 Expected = 0xA5A5A5A5u)
	{
		const uint32* Data = static_cast<const uint32*>(RHICmdList.LockBuffer(Buffer, 0, Words * 4, RLM_ReadOnly));
		if (OutHeapFull)
		{
			void* SecondCopy = malloc(size_t(Words) * 4);
			*OutHeapFull = SecondCopy == nullptr;
			free(SecondCopy);
			for (uint32 KiB = Words * 4 / 1024; OutLargestKiB && KiB >= 16; KiB /= 2)
			{
				if (void* Probe = malloc(size_t(KiB) * 1024))
				{
					free(Probe);
					*OutLargestKiB = KiB;
					break;
				}
			}
		}
		uint32 Wrong = Data ? 0 : Words;
		for (uint32 Index = 0; Data && Index < Words; ++Index)
		{
			Wrong += Data[Index] != Expected ? 1 : 0;
		}
		RHICmdList.UnlockBuffer(Buffer);
		return Wrong;
	}

	/**
	 * -MapOOMTest (web only): a read-only buffer lock with the heap exhausted. The heap is filled with 16 KiB blocks from the
	 * toolchain's malloc (not FMemory, so the engine's out-of-memory handler is not involved) until malloc fails; one run of
	 * blocks is freed for the lock's memory and every eighth block for the lock's small allocations. The lock must still
	 * return the buffer's bytes (its copy needs no second heap block) and must not write anything over static data (checked
	 * against a snapshot of [0x400, 0x10000)). In the same state, a non-zero UAV clear of a 1 MiB buffer (run with the
	 * lock's hole taken) and a 256 KiB unlock written in the command buffer's order (WebGPUWriteBufferInOrder, with less
	 * than one copy of it free) must land their bytes, read back once the blocks are freed: their staging buffers are
	 * written without a wasm-heap copy of the mapping. heap_full and largest_free_kib report what a second 1 MiB block would have found while the lock held its
	 * memory (information only: the same setup on the allocating path is the red case)
	 */
	void T15MapOutOfMemory(FRHICommandListImmediate& RHICmdList)
	{
		constexpr uint32 Bytes = 1u << 20;
		constexpr uint32 Words = Bytes / 4;
		constexpr size_t BlockBytes = 16 * 1024;
		// the upload: a quarter of the hole, so the fillers that follow it take the rest
		constexpr uint32 WrittenWords = Words / 4;
		FBufferRHIRef Buffer;
		{
			// the pattern's memory is gone before the fill, so the fill sees the heap as the lock will
			TResourceArray<uint32> Pattern;
			Pattern.Init(0xA5A5A5A5u, Words);
			const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T15Mapped"), Words)
				.AddUsage(BUF_ShaderResource).SetInitialState(ERHIAccess::SRVCompute).SetInitActionResourceArray(&Pattern);
			Buffer = RHICmdList.CreateBuffer(Desc);
			RHICmdList.SubmitAndBlockUntilGPUIdle();
		}
		const uint32 ControlWrong = T15CountWrongWords(RHICmdList, Buffer, Words);   // positive control, before the fill
		const FRHIBufferCreateDesc ClearedDesc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T15Cleared"), Words)
			.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute);
		FBufferRHIRef Cleared = RHICmdList.CreateBuffer(ClearedDesc);
		FUnorderedAccessViewRHIRef ClearedUAV = RHICmdList.CreateUnorderedAccessView(Cleared, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Cleared));
		const FRHIBufferCreateDesc WrittenDesc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T15Written"), WrittenWords)
			.AddUsage(BUF_ShaderResource).SetInitialState(ERHIAccess::SRVCompute);
		FBufferRHIRef Written = RHICmdList.CreateBuffer(WrittenDesc);
		const FRHIBufferCreateDesc OpenerDesc = FRHIBufferCreateDesc::CreateStructured<uint32>(TEXT("T15Opener"), 64)
			.AddUsage(BUF_ShaderResource | BUF_UnorderedAccess).SetInitialState(ERHIAccess::UAVCompute);
		FBufferRHIRef Opener = RHICmdList.CreateBuffer(OpenerDesc);
		FUnorderedAccessViewRHIRef OpenerUAV = RHICmdList.CreateUnorderedAccessView(Opener, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Opener));
		RHICmdList.SubmitAndBlockUntilGPUIdle();

		// The blocks are chained through their own first word, so the fill is bounded by malloc alone
		void* Newest = nullptr;
		int32 NumBlocks = 0;
		while (void* Block = malloc(BlockBytes))
		{
			*static_cast<void**>(Block) = Newest;
			Newest = Block;
			++NumBlocks;
		}
		const int32 HoleStart = NumBlocks / 2, HoleBlocks = int32(Bytes / BlockBytes) + 8;
		void* Kept = nullptr;
		int32 Index = NumBlocks - 1;
		for (void* Block = Newest; Block; --Index)
		{
			void* Older = *static_cast<void**>(Block);
			if ((Index >= HoleStart && Index < HoleStart + HoleBlocks) || (Index % 8) == 0)
			{
				free(Block);
			}
			else
			{
				*static_cast<void**>(Block) = Kept;
				Kept = Block;
			}
			Block = Older;
		}
		constexpr uintptr_t Low = 0x400, Span = 0x10000 - 0x400;
		static uint8 Snapshot[Span];
		FMemory::Memcpy(Snapshot, reinterpret_cast<const void*>(Low), Span);

		bool bHeapFull = false;
		uint32 LargestKiB = 0;
		const uint32 Wrong = T15CountWrongWords(RHICmdList, Buffer, Words, &bHeapFull, &LargestKiB);

		// The writes. The hole is held until the clear has run (its pattern buffer then has no heap block to borrow); then the
		// unlock's own memory takes it, and a zero clear first opens the command buffer, so the unlock is written in its order
		void* Hold = FMemory::Malloc(Bytes);
		RHICmdList.ClearUAVUint(ClearedUAV, FUintVector4(0x11223344u, 0x11223344u, 0x11223344u, 0x11223344u));
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		FMemory::Free(Hold);
		// The write, recorded as the RHI runs a deferred lock at its unlock, but with one copy of the upload: inside a command
		// list lambda the lock goes straight to the RHI (its memory takes the hole) and the unlock hands that memory to the
		// executor's in-order write (the zero clear before it left the command buffer open). Between the two the rest of the
		// hole is taken in 64 KiB fillers, held until the GPU is idle, so less than one copy of the upload is free while the
		// executor writes it (the every-eighth 16 KiB blocks stay free for small allocations)
		void* Fillers = nullptr;
		FRHIBuffer* WrittenBuffer = Written.GetReference();
		RHICmdList.ClearUAVUint(OpenerUAV, FUintVector4(0, 0, 0, 0));
		RHICmdList.EnqueueLambda(TEXT("T15Write"), [WrittenBuffer, &Fillers](FRHICommandListBase& InRHICmdList)
		{
			uint32* Fill = static_cast<uint32*>(GDynamicRHI->RHILockBuffer(InRHICmdList, WrittenBuffer, 0, WrittenWords * 4, RLM_WriteOnly));
			for (uint32 Word = 0; Fill && Word < WrittenWords; ++Word)
			{
				Fill[Word] = 0x5A5A5A5Au;
			}
			while (void* Filler = malloc(64 * 1024))
			{
				*static_cast<void**>(Filler) = Fillers;
				Fillers = Filler;
			}
			GDynamicRHI->RHIUnlockBuffer(InRHICmdList, WrittenBuffer);
		});
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		int32 NumFillers = 0;
		while (Fillers)
		{
			void* Next = *static_cast<void**>(Fillers);
			free(Fillers);
			Fillers = Next;
			++NumFillers;
		}
		uint32 Changed = 0;
		const uint8* Now = reinterpret_cast<const uint8*>(Low);
		for (uintptr_t At = 0; At < Span; ++At)
		{
			Changed += Now[At] != Snapshot[At] ? 1 : 0;
		}
		while (Kept)
		{
			void* Next = *static_cast<void**>(Kept);
			free(Kept);
			Kept = Next;
		}
		// read back once the heap has room again (each read-only lock takes 1 MiB of its own)
		const uint32 ClearWrong = T15CountWrongWords(RHICmdList, Cleared, Words, nullptr, nullptr, 0x11223344u);
		const uint32 WriteWrong = T15CountWrongWords(RHICmdList, Written, WrittenWords, nullptr, nullptr, 0x5A5A5A5Au);
		Report(TEXT("T15-map-out-of-memory"), NumBlocks > 0 && ControlWrong == 0 && Wrong == 0 && ClearWrong == 0 && WriteWrong == 0 && Changed == 0,
			FString::Printf(TEXT("blocks=%d control_wrong_words=%u heap_full=%d largest_free_kib=%u wrong_words=%u clear_wrong_words=%u write_fillers=%d write_wrong_words=%u low_bytes_changed=%u"),
				NumBlocks, ControlWrong, bHeapFull, LargestKiB, Wrong, ClearWrong, NumFillers, WriteWrong, Changed));
	}

	/**
	 * -MapOOMTest (web only), the bindings leg: the RHI's remaining readers of the allocating mapped-range API (the query
	 * readbacks, the debug dumps) rely on the bindings returning NULL when their copy of the mapping cannot be allocated.
	 * With the heap filled with 16 KiB blocks until malloc fails and every fourth freed (room for small allocations, no
	 * two free blocks adjacent), the executor creates two 64 KiB buffers mapped at creation and asks for their mappings
	 * with wgpuBufferGetConstMappedRange and wgpuBufferGetMappedRange. Both must return NULL without writing from address 0:
	 * [0x400, 0x10000) is unchanged
	 */
	void T15BindingsOutOfMemory(FRHICommandListImmediate& RHICmdList)
	{
		constexpr uint32 Bytes = 64 * 1024;
		RHICmdList.SubmitAndBlockUntilGPUIdle();
		void* Kept = nullptr;
		int32 NumBlocks = 0, Index = 0;
		{
			void* Newest = nullptr;
			while (void* Block = malloc(16 * 1024))
			{
				*static_cast<void**>(Block) = Newest;
				Newest = Block;
				++NumBlocks;
			}
			for (void* Block = Newest; Block; ++Index)
			{
				void* Older = *static_cast<void**>(Block);
				if (Index % 4 == 0)
				{
					free(Block);
				}
				else
				{
					*static_cast<void**>(Block) = Kept;
					Kept = Block;
				}
				Block = Older;
			}
		}
		constexpr uintptr_t Low = 0x400, Span = 0x10000 - 0x400;
		static uint8 Snapshot[Span];
		FMemory::Memcpy(Snapshot, reinterpret_cast<const void*>(Low), Span);
		int32 Created = 0, ConstNull = 0, WritableNull = 0;
		GWebGPUExecutor.EnqueueAndWait([&Created, &ConstNull, &WritableNull]()
		{
			for (int32 Which = 0; Which < 2; ++Which)
			{
				WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
				Desc.size = Bytes;
				Desc.usage = WGPUBufferUsage_CopySrc;
				Desc.mappedAtCreation = true;
				WGPUBuffer Buffer = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
				if (!Buffer)
				{
					continue;
				}
				++Created;
				const void* Mapping = Which == 0 ? wgpuBufferGetConstMappedRange(Buffer, 0, Bytes) : wgpuBufferGetMappedRange(Buffer, 0, Bytes);
				(Which == 0 ? ConstNull : WritableNull) += Mapping == nullptr ? 1 : 0;
				wgpuBufferUnmap(Buffer);
				wgpuBufferDestroy(Buffer);   // destroyed, not only released: the browser frees its mapping memory now
				wgpuBufferRelease(Buffer);
			}
		});
		uint32 Changed = 0;
		const uint8* Now = reinterpret_cast<const uint8*>(Low);
		for (uintptr_t At = 0; At < Span; ++At)
		{
			Changed += Now[At] != Snapshot[At] ? 1 : 0;
		}
		while (Kept)
		{
			void* Next = *static_cast<void**>(Kept);
			free(Kept);
			Kept = Next;
		}
		Report(TEXT("T15-bindings-out-of-memory"), NumBlocks > 0 && Created == 2 && ConstNull == 1 && WritableNull == 1 && Changed == 0,
			FString::Printf(TEXT("blocks=%d created=%d const_null=%d writable_null=%d low_bytes_changed=%u"), NumBlocks, Created, ConstNull,
				WritableNull, Changed));
	}
#endif
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
#if PLATFORM_WASM
	// As LaunchWasm.cpp: static initialization ran on the browser main thread, which keeps the EStaticInit task tag and is the
	// static thread, so IsInGameThread() there (the WebGPU executor) said yes while its thread id said no: a handled ensure on
	// every run. The game thread is this pthread (-sPROXY_TO_PTHREAD)
	emscripten_proxy_sync(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(),
		[](void*) { FTaskTagScope::SetTagNone(); }, nullptr);
	FWasmStartup::MountFileSystems("WebGPUHello");
#endif
	FTaskTagScope Scope(ETaskTag::EGameThread);
	if (int32 Ret = GEngineLoop.PreInit(ArgC, ArgV))
	{
		FPlatformMisc::LocalPrint(TEXT("WEBGPUHELLO FAIL preinit"));
		return Ret;
	}

	// Each test draws once with a new pipeline, and the RHI skips draws whose pipeline is still compiling
	// (r.WebGPU.AsyncPipelines): the tests create them synchronously
	FCommandLine::Append(TEXT(" -WebGPUSyncPipelines"));
	// The RHI without the engine (RHIInit's essentials)
	FGenericDataDrivenShaderPlatformInfo::Initialize();
	FPlatformMisc::LocalPrint(*FString::Printf(TEXT("WEBGPUHELLO engine dir %s, %d data-driven ini files, WEBGPU_ES3_1 = %d"), *FPaths::EngineDir(),
		FDataDrivenPlatformInfoRegistry::GetNumDataDrivenIniFiles(), int32(FDataDrivenShaderPlatformInfo::GetShaderPlatformFromName(FName(TEXT("SP_WEBGPU_ES3_1"))))));
	FWebGPUDynamicRHIModule& Module = FModuleManager::LoadModuleChecked<FWebGPUDynamicRHIModule>(TEXT("WebGPURHI"));
	if (!Module.IsSupported())
	{
		FPlatformMisc::LocalPrint(TEXT("WEBGPUHELLO FAIL rhi-not-supported"));
		return 2;
	}
	GDynamicRHI = Module.CreateRHI(ERHIFeatureLevel::ES3_1);
	GDynamicRHI->Init();
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	RHICmdList.SetGPUMask(FRHIGPUMask::All());
	TArray<uint32> PixelFormatByteWidth;
	PixelFormatByteWidth.AddZeroed(PF_MAX);
	for (int32 Index = 0; Index < PF_MAX; ++Index) { PixelFormatByteWidth[Index] = GPixelFormats[Index].BlockBytes; }
	RHIPostInit(PixelFormatByteWidth);
	// Binds the immediate list's graphics context and creates the global resources (as the engine loop does after RHIInit)
	FRenderResource::InitPreRHIResources();
	FPlatformMisc::LocalPrint(*FString::Printf(TEXT("WEBGPUHELLO adapter %s"), *GRHIAdapterName));

	FString FailCreateBufferCase;
	if (FParse::Value(FCommandLine::Get(), TEXT("FailCreateBufferTest="), FailCreateBufferCase))
	{
		// T17 ends the run: it returns only when the RHI did not stop (a failure), and no fault it armed may reach another test
		T17FailCreateBuffer(RHICmdList, FailCreateBufferCase);
		FPlatformMisc::LocalPrint(*FString::Printf(TEXT("WEBGPUHELLO FAIL %s"), *GFirstFailure));
		GLog->Flush();
#if PLATFORM_WASM
		FWasmStartup::ExitProcess(1); // does not return
#else
		FPlatformMisc::RequestExitWithStatus(true, 1, TEXT("WebGPUHello T17 done"));
		return 1;
#endif
	}
#if !PLATFORM_WASM
	if (FParse::Param(FCommandLine::Get(), TEXT("DawnMappedCreateProbe")))
	{
		DawnMappedCreateProbe();
	}
#endif
	CreateShaders();
	T1Clear(RHICmdList);
	T2Triangle(RHICmdList);
	T3Winding(RHICmdList);
	T4Depth(RHICmdList);
	T5Texture(RHICmdList);
	T6Uniforms(RHICmdList);
	T7Compute(RHICmdList);
	T8Copies(RHICmdList);
	T9Msaa(RHICmdList);
	T10Draws(RHICmdList);
	T11BC1(RHICmdList);
	T12DepthSample(RHICmdList);
	T13GPUScene(RHICmdList);
	T14GBuffer(RHICmdList);
	T16Readbacks(RHICmdList);
	T19TwinCoherence(RHICmdList);
	if (FParse::Param(FCommandLine::Get(), TEXT("present")))
	{
		PresentTriangle(RHICmdList);
	}
#if PLATFORM_WASM
	if (FParse::Param(FCommandLine::Get(), TEXT("MapOOMTest")))
	{
		T15MapOutOfMemory(RHICmdList);
		T15BindingsOutOfMemory(RHICmdList);
	}
#endif
	RHICmdList.SubmitAndBlockUntilGPUIdle();

	const int32 Errors = GWebGPUErrorCount.load();
	Report(TEXT("webgpu-errors"), Errors == 0, FString::Printf(TEXT("%d"), Errors));
	const FString Result = GFailures == 0 ? FString(TEXT("WEBGPUHELLO PASS")) : FString::Printf(TEXT("WEBGPUHELLO FAIL %s"), *GFirstFailure);
	FPlatformMisc::LocalPrint(*Result);
	GLog->Flush();
#if PLATFORM_WASM
	FWasmStartup::ExitProcess(GFailures == 0 ? 0 : 1);
#else
	FPlatformMisc::RequestExitWithStatus(true, GFailures == 0 ? 0 : 1, TEXT("WebGPUHello done"));
	return GFailures == 0 ? 0 : 1;
#endif
}
