// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API RENDERCORE_API

class FRHICommandListImmediate;

namespace UE::RenderCore
{

/** Begins a render thread frame: frame number, trace and GPU breadcrumb, OnBeginFrameRT. Render thread only. */
UE_API void BeginFrameRenderThread(FRHICommandListImmediate& RHICmdList, uint64 CurrentFrameCounter);

/** Ends the frame BeginFrameRenderThread began: ages the resource pools, OnEndFrameRT, RHI end of frame. Render thread only. */
UE_API void EndFrameRenderThread(FRHICommandListImmediate& RHICmdList, uint64 CurrentFrameCounter);

/** Ages the render target, RDG and custom resource pools by one frame. EndFrameRenderThread calls it once per frame. */
UE_API void TickResourcePools(FRHICommandListImmediate& RHICmdList);

}

#undef UE_API
