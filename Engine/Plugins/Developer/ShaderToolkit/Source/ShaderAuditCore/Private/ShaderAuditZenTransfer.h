// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Experimental/BuildServerInterface.h"
#include "Serialization/CompactBinary.h"
#include "Templates/UniquePtr.h"

namespace UE::ShaderAudit
{
	enum class EShaderAuditZenTransferStatus : uint8
	{
		Queued,
		Active,
		Succeeded,
		Failed,
		Canceled
	};

	struct FShaderAuditZenTransferRequest
	{
		FCbObjectId BuildId;
		FString Namespace;
		FString Bucket;
		/** Exact manifest path relative to the build root, forward slashes only, no wildcards. */
		FString RelativeFilePath;
		uint64 ExpectedRawSize = 0;
		/** Caller-owned directory; each attempt creates a new private child directory under it. */
		FString StagingRoot;
	};

	/**
	 * One download of a single exact file into a private staging directory.
	 * Game-thread only. Does not own the service; the caller must cancel or drop handles before destroying it.
	 * Destruction cancels a queued or active transfer. The staging directory is deleted on destruction after Succeeded or Failed. After Cancel the external process may still
	 * write into it, so it is left on disk.
	 */
	class FShaderAuditZenTransfer
	{
	public:
		/** Returns null and fills OutError if the service is not connected, the request is invalid, or staging cannot be created. */
		[[nodiscard]] static TUniquePtr<FShaderAuditZenTransfer> Start(
			UE::Zen::Build::FBuildServiceInstance& Service,
			const FShaderAuditZenTransferRequest& Request,
			FString& OutError);

		~FShaderAuditZenTransfer();

		FShaderAuditZenTransfer(const FShaderAuditZenTransfer&) = delete;
		FShaderAuditZenTransfer& operator=(const FShaderAuditZenTransfer&) = delete;

		/** Polls the engine transfer; Succeeded only when the engine reports success and the staged file has the expected size. */
		EShaderAuditZenTransferStatus UpdateStatus();

		/** Requests cancellation only while Queued or Active; returns whether a request was sent. */
		bool Cancel();

		bool GetOverallProgress(FString& OutLabel, FString& OutDetail, float& OutPercent) const;

		/** Valid only once UpdateStatus returned Succeeded; the file is not verified by hash. */
		const FString& GetStagedFilePath() const
		{
			return StagedFilePath;
		}

		const FString& GetError() const
		{
			return Error;
		}

		static bool IsValidRelativeFilePath(const FString& RelativeFilePath);

	private:
		FShaderAuditZenTransfer() = default;

		bool IsFinished() const;

		UE::Zen::Build::FBuildServiceInstance::FBuildTransfer Transfer;
		FString StagingDirectory;
		FString ExpectedFilePath;
		FString StagedFilePath;
		FString Error;
		uint64 ExpectedRawSize = 0;
		EShaderAuditZenTransferStatus Status = EShaderAuditZenTransferStatus::Queued;
	};
}
