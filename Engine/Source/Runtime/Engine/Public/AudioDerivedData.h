// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Memory/SharedBuffer.h"

#if WITH_EDITORONLY_DATA
#include "Containers/SharedString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#endif

#include "AudioDerivedData.generated.h"

class IAudioFormat;
class USoundWave;
struct FPlatformAudioCookOverrides;
struct FAudioCookInputs;


/**
 * Struct that's serialized into the DDC record for "Audio" DDC task.
 * Filled in by the encoders, additional relevant state is passed back here.
 * Like decisions make during encoding, like resampling, transformations etc.
 */
USTRUCT()
struct FAudioCookOutputs
{
	GENERATED_BODY()

	/**
	 * Get the expected ID of this struct. uint32 so we can peek at memory.
	 * @return uint32 Id.
	 */
	static uint32 GetId()
	{
		// Magic value is "ACO"
		return ((uint32)'O' << 16 | (uint32)'C' << 8 | (uint32)'A');
	}

	/**
	 * Gets the current Version expected. Any other versions would be an error.
	 * @return int32 Version.
	 */
	static int32 GetVersion();

	/**
	 * Serializer (read/write)
	 * @param Ar Reader/Writer Archive.
	 * @return True if successfully read/written, false otherwise.
	 */
	bool Serialize(FArchive& Ar);

	UPROPERTY()
	uint32 Id = GetId();
	
	UPROPERTY()
	int32 Version = GetVersion();

	/**
	 * Final channel count that was encoded by the IAudioFormat
	 */
	UPROPERTY()
	int32 NumChannels = 0;

	/**
	 * Final Sample rate that was encoded by IAudioFormat 
	 */
	UPROPERTY()
	int32 SampleRate = 0;

	/**
	 * Number of frames in the encoded data.
	 */
	UPROPERTY()
	uint32 NumFrames = 0;

	/**
	 * The Binary output of the IAudioFormat. 
	 */
	UPROPERTY()
	TArray<uint8> EncodedData;
};

class FDerivedAudioDataCompressor
{
private:
	TUniquePtr<FAudioCookInputs> CookInputs;

public:
	ENGINE_API FDerivedAudioDataCompressor(USoundWave* InSoundNode, FName InBaseFormat, FName InHashedFormat, const FPlatformAudioCookOverrides* InCompressionOverrides, const ITargetPlatform* InTargetPlatform=nullptr);
	ENGINE_API ~FDerivedAudioDataCompressor();

	const TCHAR* GetPluginName() const
	{
		return TEXT("Audio");
	}

	ENGINE_API const TCHAR* GetVersionString() const;

	ENGINE_API FString GetPluginSpecificCacheKeySuffix() const;
	
	ENGINE_API bool IsBuildThreadsafe() const;

	ENGINE_API bool Build(TArray<uint8>& OutData);

	ENGINE_API FString GetDebugContextString() const;
};

#if WITH_EDITORONLY_DATA
/**
 * Fetches compressed audio from the cache, and builds and stores it on a miss.
 *
 * The fetch starts on construction. On a miss, the build runs on a worker when the request is not blocking and the
 * compressor allows parallel builds, and otherwise runs on the thread that calls Wait. Destroying the request cancels
 * it and waits for it.
 */
class FDerivedAudioDataRequest
{
public:
	FDerivedAudioDataRequest(TUniquePtr<FDerivedAudioDataCompressor>&& Compressor, UE::DerivedData::EPriority Priority);
	~FDerivedAudioDataRequest();

	FDerivedAudioDataRequest(const FDerivedAudioDataRequest&) = delete;
	FDerivedAudioDataRequest& operator=(const FDerivedAudioDataRequest&) = delete;

	/** Returns true if the fetch and any build on a worker are complete. A build on the waiting thread may remain. */
	bool Poll() const;

	/** Waits for the fetch and completes the build if one is required. */
	void Wait();

	/** Returns the compressed audio after Wait, or a null buffer if the fetch and build both failed. */
	const FSharedBuffer& GetData() const { return Data; }

	/** Returns whether the compressed audio was built after Wait, rather than fetched from the cache. */
	bool WasBuilt() const { return bWasBuilt; }

private:
	void Build();

	TUniquePtr<FDerivedAudioDataCompressor> Compressor;
	UE::FSharedString Name;
	UE::DerivedData::FCacheKey Key;
	FSharedBuffer Data;
	bool bBuildOnWorker = false;
	bool bNeedsBuild = false;
	bool bWasBuilt = false;
	UE::DerivedData::FRequestOwner Owner;
};
#endif // WITH_EDITORONLY_DATA
