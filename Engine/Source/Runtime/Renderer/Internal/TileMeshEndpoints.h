// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

/** Endpoints offered by tile mesh renders (IRendererModule::DrawTileMesh), e.g. canvas items drawing a mesh with a material. */
namespace UE::Renderer::TileMesh::Endpoints
{
	/** Tile renders answer requests in this context, whatever their family's RenderContext: set it as FRequest::Context. */
	inline const FLazyName RenderContext(TEXT("TileMesh"));

	inline const FLazyName MaterialTexCoordScalesEndpoint(TEXT("Material.TexCoordScales"));
	inline const FLazyName MaterialTexCoordScalesOutput(TEXT("Scales"));
}
