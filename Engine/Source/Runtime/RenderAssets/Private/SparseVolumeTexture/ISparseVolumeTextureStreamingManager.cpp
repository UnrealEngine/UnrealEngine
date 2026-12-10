// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SparseVolumeTexture/ISparseVolumeTextureStreamingManager.h"

namespace UE
{
namespace SVT
{

// The streaming manager of a process without the layers above RenderAssets: it streams nothing.
static class FNullStreamingManager final : public IStreamingManager
{
	virtual void Add_GameThread(UStreamableSparseVolumeTexture*) override {}
	virtual void Remove_GameThread(UStreamableSparseVolumeTexture*) override {}
	virtual void Request_GameThread(UStreamableSparseVolumeTexture*, uint32, float, float, float, EStreamingRequestFlags) override {}
	virtual void Update_GameThread() override {}
	virtual void Request(UStreamableSparseVolumeTexture*, uint32, float, float, float, EStreamingRequestFlags) override {}
	virtual void BeginAsyncUpdate(FRDGBuilder&, bool) override {}
	virtual void EndAsyncUpdate(FRDGBuilder&) override {}
	virtual const FStreamingDebugInfo* GetStreamingDebugInfo(FRDGBuilder&) const override { return nullptr; }
} GNullStreamingManager;

static IStreamingManager* GStreamingManager = &GNullStreamingManager;

IStreamingManager& GetStreamingManager()
{
	return *GStreamingManager;
}

void SetStreamingManager(IStreamingManager* StreamingManager)
{
	GStreamingManager = StreamingManager ? StreamingManager : &GNullStreamingManager;
}

}
}
