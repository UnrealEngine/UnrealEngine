// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloaderCommon.h"

/** One attempt at one link. */
struct FArtifactDownloaderSpec
{
	/** Signed URL. Never logged. */
	FString Url;

	/** Absolute. Its folder exists. */
	FString PartPath;

	/** Bytes in the whole file. */
	int64 ExpectedSize = 0;

	/** Bytes already in the part. 0 starts the file again. */
	int64 ResumeFrom = 0;
};

/** Bytes in the part so far, the resumed ones included. */
DECLARE_DELEGATE_OneParam(FOnArtifactEngineProgress, const int64 /*BytesDone*/);

/**
 * Errors: NetworkFailed for a drop, ServiceError with the status for a refused link, 416 too.
 * Corrupt for extra bytes or a wrong size or hash. DiskFull or TargetNotWritable for the disk.
 */
DECLARE_DELEGATE_OneParam(FOnArtifactEngineResult, const FArtifactResult&);

/** Stops a verify. Copies share the same verify. An empty one does nothing. */
class FArtifactVerifyHandle
{
public:
	FArtifactVerifyHandle() = default;

	/** True from VerifyAsync until the result fired or Cancel ran. */
	bool IsRunning() const;

	/** The worker stops at the next chunk. The result does not fire. Game thread only. */
	void Cancel();

	/** Cancel, then block until the worker has let go of the file. For shutdown. */
	void CancelAndWait();

private:
	friend class FArtifactDownloaderEngine;

	struct FState;
	TSharedPtr<FState, ESPMode::ThreadSafe> State;
};

/**
 * Streams one link into a part file, one attempt at a time. Game thread only, callbacks too.
 * Held by value by its one owner. Destroying it cancels, and no callback fires after.
 */
class FArtifactDownloaderEngine
{
public:
	FArtifactDownloaderEngine();

	/** Same as Cancel. */
	~FArtifactDownloaderEngine();

	FArtifactDownloaderEngine(const FArtifactDownloaderEngine&) = delete;
	FArtifactDownloaderEngine& operator=(const FArtifactDownloaderEngine&) = delete;

	/** One attempt from ResumeFrom, then OnResult once. An error when it cannot start, with no callback. */
	FArtifactResult Start(const FArtifactDownloaderSpec& Spec, FOnArtifactEngineProgress OnProgress, FOnArtifactEngineResult OnResult);

	/** Stops and closes the part. After it nothing is written and no callback fires. */
	void Cancel();

	/** True from a Start that succeeded until OnResult fired or Cancel ran. */
	bool IsRunning() const;

	/** Bytes in the part so far, the resumed ones included. 0 when not running. */
	int64 GetBytesDone() const;

	/** Size, then sha256, on a worker. OnDone on the game thread, unless cancelled. */
	[[nodiscard]] static FArtifactVerifyHandle VerifyAsync(
	    const FString& Path, const int64 ExpectedSize, const FString& Sha256Hex, FOnArtifactEngineResult OnDone
	);

private:
	struct FImpl;
	TSharedRef<FImpl, ESPMode::ThreadSafe> Impl;
};
