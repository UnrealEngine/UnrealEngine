// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"

class FArchive;
class ITargetPlatform;
namespace UE::Cook { class IMPCollector; }
namespace UE::Cook { class IShaderRecompileRequest; }

#define UE_API RENDERCOOKER_API

namespace UE::Cook
{

/**
 * What shader cooking needs from the layers above it. The editor implements it. A process that sets none has global
 * shaders but no materials, and compiles with GShaderCompileJobManager.
 */
class IShaderCookHost
{
public:
	virtual ~IShaderCookHost() = default;

	virtual void SkipShaderCompilation(bool bSkip) = 0;
	virtual void SetAllowForIncompleteShaderMaps(bool bAllow) = 0;
	virtual void WriteShaderStats() = 0;
	/** Compiles the platform's global shaders, all of them or only the changed ones, and saves them into OutputDirectory. */
	virtual void RecompileGlobalShaders(const FString& PlatformName, bool bChangedOnly, const FString& OutputDirectory) = 0;
	/** Null if the process cannot recompile shaders for a client. */
	virtual TUniquePtr<IShaderRecompileRequest> ReadShaderRecompileRequest(const FString& PlatformName, FArchive& Ar) = 0;
	/** Recompiles the shaders whose source changed. Returns whether any did. */
	virtual bool RecompileChangedShaders(const FString& PlatformName) = 0;
	/** Takes the arguments of the ShaderPipelineCacheTools commandlet and returns its exit code. */
	virtual int32 RunShaderPipelineCacheTools(const FString& Args) = 0;
	/** Sends the shader compiler stats of a multiprocess cook from the workers to the coordinator. The caller registers and owns it. Null if there are none to send. */
	virtual IMPCollector* CreateShaderStatsCollector(bool bCoordinator) = 0;
	/** MetadataDirectories is parallel to TargetPlatforms. */
	virtual void ShutdownShaderCompilers(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TConstArrayView<FString> MetadataDirectories) = 0;
};

/** Sets the host of the process. It has to outlive every cook. */
UE_API void SetShaderCookHost(IShaderCookHost& Host);
UE_API IShaderCookHost& GetShaderCookHost();

} // namespace UE::Cook

#undef UE_API
