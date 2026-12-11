// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderCooker/ITextureCookHost.h"

#include "Engine/TextureDefines.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/QueuedThreadPool.h"
#include "TargetPlatformQueries.h"

namespace UE::Cook
{

class FDefaultTextureCookHost final : public ITextureCookHost
{
public:
	virtual FQueuedThreadPool* GetThreadPool() override { return GLargeThreadPool; }
	virtual EQueuedWorkPriority GetBasePriority(UTexture& Texture) override { return EQueuedWorkPriority::Normal; }
	virtual bool IsAsyncCompilationCancelable() override { return false; }
	virtual const UTextureLODSettings& GetLODSettings(const ITargetPlatform& TargetPlatform) override { return UE::TargetPlatformQueries::GetLODSettings(TargetPlatform); }
	virtual bool SupportsStreaming(ETextureClass TextureClass) override { return false; }
	virtual bool IsStreamable(const UTexture& Texture, const ITargetPlatform& TargetPlatform) override { return false; }
	virtual void PrewarmVirtualTextureChunk(FVirtualTextureDataChunk& Chunk) override {}
};

static FDefaultTextureCookHost GDefaultTextureCookHost;
static ITextureCookHost* GTextureCookHost = &GDefaultTextureCookHost;

void SetTextureCookHost(ITextureCookHost& Host)
{
	GTextureCookHost = &Host;
}

ITextureCookHost& GetTextureCookHost()
{
	return *GTextureCookHost;
}

} // namespace UE::Cook
