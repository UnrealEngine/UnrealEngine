// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * The timed steps of the cached bake and of the texture request, and the largest image side they accept. The blocking
 * render graphs and the buffers that live across graphs are module-internal (Private/Baking/GraphStepsPrivate.h).
 */
namespace UE::TextureSynthesis::Baking
{
/**
 * One timed step of a bake or a request. CPUSeconds is the game-thread work of the step outside the render command.
 * GPUSeconds is the wall-clock time of the step's render command, from the enqueue to the return of the wait: graph
 * build, uploads, every pass, the wait until the GPU is idle and the readback copies. bCached marks a step whose result
 * came from a cache; its times are zero.
 */
struct FGPUStepTiming
{
	FString Name;
	double CPUSeconds = 0.0;
	double GPUSeconds = 0.0;
	bool bCached = false;
};

/** The largest side of an image that the bakes and the request accept. */
constexpr int32 MaxGPUImageSide = 8192;
}
