// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/QueuedThreadPool.h"

class ITargetPlatform;
class UTexture;
class UTextureLODSettings;
enum class ETextureClass : uint8;
struct FVirtualTextureDataChunk;

#define UE_API RENDERCOOKER_API

namespace UE::Cook
{

/**
 * What texture cooking needs from the layers above it. The engine implements it. A process that sets none builds on
 * the large thread pool at normal priority and cooks textures as not streamable.
 */
class ITextureCookHost
{
public:
	virtual ~ITextureCookHost() = default;

	virtual FQueuedThreadPool* GetThreadPool() = 0;
	virtual EQueuedWorkPriority GetBasePriority(UTexture& Texture) = 0;
	virtual bool IsAsyncCompilationCancelable() = 0;
	virtual const UTextureLODSettings& GetLODSettings(const ITargetPlatform& TargetPlatform) = 0;
	/** Whether the engine streams textures of this class at all. */
	virtual bool SupportsStreaming(ETextureClass TextureClass) = 0;
	virtual bool IsStreamable(const UTexture& Texture, const ITargetPlatform& TargetPlatform) = 0;
	/** Makes the last chunk of a virtual texture built off the game thread available to the streamer ahead of the first request. */
	virtual void PrewarmVirtualTextureChunk(FVirtualTextureDataChunk& Chunk) = 0;
};

/** Sets the host of the process. It has to outlive every texture build. */
UE_API void SetTextureCookHost(ITextureCookHost& Host);
UE_API ITextureCookHost& GetTextureCookHost();

} // namespace UE::Cook

#undef UE_API
