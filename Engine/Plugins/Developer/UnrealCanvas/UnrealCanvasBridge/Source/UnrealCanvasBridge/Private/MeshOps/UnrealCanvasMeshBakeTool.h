// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UnrealCanvasMCPToolMacro.h"

/** MCP tool: bakes a source mesh's look onto a target mesh's UVs (texture
 *  transfer of every glTF map the source has, plus a tangent-space normal map
 *  of the source's surface detail) and writes a textured .glb and one .png per
 *  map. Used after retopology, remeshing, simplification or UV unwrapping, which
 *  leave the original textures misaligned. Tool name: BakeMeshTextures */
DECLARE_UNREALCANVAS_MCP_TOOL_ASYNC(FUnrealCanvasBakeMeshTexturesTool, "BakeMeshTextures");
