// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphDefinitions.h"
#include "Templates/UniquePtr.h"

class FGlobalShaderMap;
class FOutputDevice;
class FSceneViewFamily;
struct FRDGTextureDesc;

namespace UE::Renderer::ViewModes
{
	class IRenderTargetViewModeCompositor;
}

/**
 * The "vis" console command: displays a texture the render graph wrote
 */
namespace UE::Renderer::VisualizeTexture
{
	enum class EInputValueMapping : uint8
	{
		Color,
		Depth,
		Shadow
	};

	enum class EShaderOp : uint8
	{
		Frac,
		Saturate
	};

	/** How texture values map to colors. */
	struct FConfig
	{
		float RGBMul = 1.0f;
		float AMul = 0.0f;

		// -1=off, 0=R, 1=G, 2=B, 3=A
		int32 SingleChannel = -1;
		float SingleChannelMul = 0.0f;

		EShaderOp ShaderOp = EShaderOp::Frac;
		uint32 MipIndex = 0;
		uint32 ArrayIndex = 0;

		/** Cube maps unwrap to 4x3 faces, rather than a 2:1 longitudinal projection. */
		bool bCubePixelPerfect = false;
	};

	/** How the values of a texture with this description are shown. */
	EInputValueMapping GetInputValueMapping(const FRDGTextureDesc& Desc);

	/**
	 * Decodes a texture into a displayable B8G8R8A8 texture. Returns the input when VisualizeTexture isn't supported.
	 * StencilTexture: optional R8_UINT texture of the same size, shown in alpha for depth.
	 */
	FRDGTextureRef AddVisualizeTexturePass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FRDGTextureRef InputTexture, const FConfig& Config, EInputValueMapping InputValueMapping, FRDGTextureRef StencilTexture = nullptr);

	/** Decodes a texture into a displayable B8G8R8A8 texture, with the default configuration. */
	FRDGTextureRef AddVisualizeTexturePass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FRDGTextureRef InputTexture);

	/** Decodes the alpha channel of a texture into a displayable B8G8R8A8 texture. */
	FRDGTextureRef AddVisualizeTextureAlphaPass(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FRDGTextureRef InputTexture);

	/** Handles the VisualizeTexture / Vis console command. Game thread. */
	void ParseCommands(const TCHAR* Cmd, FOutputDevice& Ar);

	TUniquePtr<ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor();

	/** Whether the view family's textures are being visualized. Rendering thread. */
	bool IsVisualizedViewFamily(const FSceneViewFamily& ViewFamily);

	/** Whether "vis view=<Name>" selected this name. Game thread. */
	bool IsNamedView(const TCHAR* Name);
}
