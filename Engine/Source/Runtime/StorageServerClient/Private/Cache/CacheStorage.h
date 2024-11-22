// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoChunkId.h"
#include "IO/IoBuffer.h"

#if !UE_BUILD_SHIPPING

namespace StorageServer
{
	// Bulk storage for caching, transactions are async, non-atomic, best effort, data might be corrupted.
	class ICacheStorage
	{
	public:
		virtual ~ICacheStorage() = default;

		// returns true if cache was created/truncated this session and all data should be assumed lost
		virtual bool IsNewlyCreatedStorage()
		{
			return bNewlyCreatedStorage;
		}

		virtual void Flush() = 0;

		virtual uint64 GetSize() const = 0;

		virtual void Invalidate(const uint64 Offset, const uint64 Size) = 0;

		virtual FIoBuffer Read(
			const uint64 Offset,
			const uint64 ReadSize,
			TOptional<FIoBuffer> OptDestination
		) = 0;

		virtual void WriteAsync(
			const uint64 Offset,
			const void* Buffer,
			const uint64 WriteSize
		) = 0;

	protected:
		bool bNewlyCreatedStorage = false;

		// Limit cache file size to 2GB to stay below file system limitations
		static constexpr uint64 MaxCacheFileSize = 2ull * 1024 * 1024 * 1024;
	};
}

#endif