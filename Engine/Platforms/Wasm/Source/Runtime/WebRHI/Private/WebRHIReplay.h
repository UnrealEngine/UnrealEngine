// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHICommands.h"

namespace UE::WebRHI
{
	// Executor thread: replays a context's commands into a command encoder and submits it.
	// The immediate context's bindings carry over between its streams; other contexts' streams start unbound.
	void ReplayStream(FWebCommandStream& Stream, bool bImmediateContext);
	void ReplayEndFrame();
	void ReplayShutdown();

	// Presents the executor has finished, for frame pacing
	uint64 GetCompletedPresents();
	void WaitForPresents(uint64 Count);

	// Executor thread: a one-off encoder for readbacks, submitted at once
	WGPUCommandEncoder BeginImmediateEncoder();
	uint64 SubmitImmediateEncoder(WGPUCommandEncoder Encoder);
	// Reads a range of a MapRead buffer once the GPU is done with it, then runs Done (false when the map fails, leaving Out unwritten); the executor is never blocked
	void MapAndReadAsync(WGPUBuffer Buffer, uint64 Offset, uint64 Size, void* Out, TUniqueFunction<void(bool bMapped)>&& Done);
	WGPUTexture GetTextureHandle(FWebGpuTexture* Texture);
}
