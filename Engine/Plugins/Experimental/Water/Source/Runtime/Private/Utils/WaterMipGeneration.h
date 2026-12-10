// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphDefinitions.h"
#include "Containers/ArrayView.h"

namespace WaterMipGeneration
{
	/** Generate mips for matching square power-of-two PF_FloatRGBA textures, with up to four levels per dispatch.
	 * Textures with mip work require TexCreate_UAV on the compute path and TexCreate_RenderTargetable on the raster fallback.
	 * Single-mip textures are ignored. OpenGL and platforms without typed stores use the engine fallback.
	 */
	void Generate(FRDGBuilder& GraphBuilder, TConstArrayView<FRDGTextureRef> Textures);
}
