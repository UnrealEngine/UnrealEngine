// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class UAsyncFunctionResult;
class UAsyncFunctionResultVoid;
struct FAddressInfoResult;

namespace UE
{
	struct FHttpClientParams;
	class IHttpClient;
}

namespace UE::FileSystemToolset::Private
{
	inline constexpr int64 MaximumTextReadResultBytes = 1024 * 1024;
	inline constexpr int64 MaximumTextReadSourceLineBytes = 2 * MaximumTextReadResultBytes + sizeof(UTF16CHAR);
	inline constexpr int64 FileReadBufferBytes = 64 * 1024;
	inline constexpr int32 MaximumReadLineCount = 1000;
	inline constexpr int32 DefaultReadLineCount = MaximumReadLineCount;
	inline constexpr int64 MaximumEditableTextFileBytes = 1024 * 1024;
	inline constexpr int32 MaximumListedEntryCount = 1000;
	inline constexpr int32 MaximumScannedDirectoryEntryCount = 100000;
	inline constexpr int32 DefaultListedEntryCount = MaximumListedEntryCount;
	inline constexpr int64 MaximumImageFileBytes = 64 * 1024 * 1024;
	inline constexpr int32 MaximumDownloadResponseBytes = 1024 * 1024 * 1024;
	inline constexpr uint32 DownloadTimeoutMilliseconds = 30000;
	inline constexpr double DownloadTimeoutSeconds = DownloadTimeoutMilliseconds / 1000.0;

	FILESYSTEMTOOLSET_API bool ExceedsDeclaredDownloadResponseLimit(uint64 ContentLength);
	FILESYSTEMTOOLSET_API bool ExceedsDownloadResponseLimit(int64 ExistingBytes, int64 AdditionalBytes);
	FILESYSTEMTOOLSET_API bool IsBlockedAddressBytes(TConstArrayView<uint8> Address);
	FILESYSTEMTOOLSET_API FString MakeDirectoryEntryPath(const FString& DirectoryPath, const FString& EntryName);
	FILESYSTEMTOOLSET_API FHttpClientParams MakeDownloadHttpClientParams();
	void InitializeDownloadHttpClient();
	void ShutdownDownloadHttpClient();
	FILESYSTEMTOOLSET_API bool PollAddressResolution(const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe>& CompletionClaimed, double DeadlineSeconds, UAsyncFunctionResult& InOutResult);
	FILESYSTEMTOOLSET_API bool PollRequestCancellation(const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe>& CompletionClaimed, TFunctionRef<void()> CancelRequest, UAsyncFunctionResult& InOutResult);
	void RaiseFileSystemError(const FString& Message);
	void SetAsyncError(UAsyncFunctionResult& Result, const FString& Message);
	bool TryPrepareFileForWrite(const FString& FullPath, FString& OutError);
	bool MoveTemporaryFile(const FString& FullPath, const FString& TemporaryPath, bool bFileExists, FString& OutError);
	FILESYSTEMTOOLSET_API bool TryResolvePath(const FString& Path, bool bRequireWritable, FString& OutFullPath);
	FILESYSTEMTOOLSET_API FString WriteDownloadFile(const FString& FullPath, TArray<uint8>&& ContentBytes, bool bOverwrite, const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe>& CompletionClaimed, bool& bOutCompletionClaimed);
#if WITH_DEV_AUTOMATION_TESTS
	FILESYSTEMTOOLSET_API void QueueDownloadResultForTesting(UAsyncFunctionResultVoid& Result, FString Error);
	FILESYSTEMTOOLSET_API void SetDownloadHttpClientForTesting(IHttpClient* HttpClient);
	FILESYSTEMTOOLSET_API void SetDownloadAddressInfoForTesting(const FAddressInfoResult* AddressInfo);
#endif
}
