// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"

class UObject;
struct FMeshDescription;
struct FMeshBuildSettings;
struct FOverlappingCorners;

namespace UE::MeshBuilderCommon
{
	// Build a render mesh description with BuildSettings. Updates RenderMeshDescription in place and
	// fills OutOverlappingCorners with the overlapping-corner data computed during the build.
	MESHBUILDERCOMMON_API void SetupRenderMeshDescription(FMeshBuildSettings& BuildSettings, UObject* Owner, FMeshDescription& RenderMeshDescription, bool bForNanite, bool bNeedTangents, FOverlappingCorners& OutOverlappingCorners);
}
