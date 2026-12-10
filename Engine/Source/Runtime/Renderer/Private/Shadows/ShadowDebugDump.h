// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FSceneRenderer;
class FShaderParametersMetadata;

#define UE_SHADOW_DEBUG_DUMP !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

namespace UE::Shadow::Debug
{
#if UE_SHADOW_DEBUG_DUMP
	/**
	 * Writes this renderer's part of the frame armed by r.Shadow.Debug.Dump: the request list (every FProjectedShadowInfo in AllProjectedShadows;
	 * occluded per-object shadows are only occlusion queried and are not listed), the sorted shadow depth mesh draw commands and the shadow
	 * view uniform buffer fields, one file each, replacing an earlier dump with the same label. Call on the render thread once every shadow
	 * depth pass setup task has completed and before the graph executes. A no-op unless a dump is armed.
	 */
	void DumpRendererShadows(FSceneRenderer& Renderer);

	/** Whether a dump is armed or being written, so shadow setup keeps what the dump reads. Render thread only. */
	bool IsDumpPending();

	/**
	 * Appends one "Prefix.Member = values" line per leaf member of a shader parameter struct, by reflection: nested and included structs
	 * recurse, arrays list every element, resources print <set> or <null> (their pointers differ per run and per path).
	 */
	void AppendParameterFields(FString& Out, const FShaderParametersMetadata& Metadata, const uint8* Data, const FString& Prefix);
#else
	inline void DumpRendererShadows(FSceneRenderer& Renderer)
	{
	}
#endif
}
