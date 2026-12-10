// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderLibraryChunkDataGenerator.h: parts of shader library that are only used in the editor
=============================================================================*/

#pragma once

#include "Commandlets/IChunkDataGenerator.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class FName;
class FSandboxPlatformFile;
class ITargetPlatform;
namespace UE::Cook { class FCookDirector; }

/**
 * Implementation for splitting shader library into chunks when creating streaming install manifests.
 */
class FShaderLibraryChunkDataGenerator : public IChunkDataGenerator
{
	/** As a temporary/transitional feature, allow opting out from chunking per platform. */
	bool bOptedOut;

	/** Temporary/transitional - this holds the platform name whose ini we checked for the opt out. */
	FString PlatformNameUsedForIni;

	UE::Cook::FCookDirector& Cooker;
	TMap<int32, int64> AdditionalGeneratedBytes;

public:

	/** Target platform passed in MUST match target platform to generate chunks for. This is checked.*/
	FShaderLibraryChunkDataGenerator(UE::Cook::FCookDirector& InCooker, const ITargetPlatform* TargetPlatform);
	virtual ~FShaderLibraryChunkDataGenerator() = default;

	//~ IChunkDataGenerator
	virtual void BeginGenerateChunkDataFiles(FBeginGenerateContext& Context) override;
	virtual int64 GetAdditionalGeneratedBytes(int32 ChunkId, const ITargetPlatform* TargetPlatform) const override;
	virtual void GenerateChunkDataFiles(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const ITargetPlatform* TargetPlatform,
		FSandboxPlatformFile* InSandboxFile, TArray<FString>& OutChunkFilenames) override;
};
