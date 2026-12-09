// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace JOULE
{
	struct FBuildContext;
	struct FDeferDoneSink;
	struct FJOULEMesh;
	struct FJOULEResult;
	struct FVizSink;

	/** Stream the coarse and fine transfer meshes to the sink, then the held-back done event */
	void EmitVizTransfer(const FBuildContext& Ctx, FVizSink* Rec, FDeferDoneSink& DeferDone, const FJOULEMesh& InputMesh,
	                     const FJOULEResult& Result);
}
