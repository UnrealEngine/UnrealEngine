// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CacheJournal.h"

#include "CoreMinimal.h"
#include "Serialization/MemoryReader.h"

#if !UE_BUILD_SHIPPING

namespace StorageServer
{
	inline constexpr uint32 GMaxSectionEntries = 1000;
	inline constexpr uint32 JOURNAL_PAGE_SIZE = 128 * 1024;

	enum class EPageType : uint8
	{
		Chunk,
		ChunkInfo
	};

	struct FJournalChunkInfoEntry
	{
		FIoChunkId ChunkId;
		FCacheChunkInfo ChunkInfo;
	};

	struct FPageDescriptor
	{
		EPageType Type;
		int32 NumEntries;
		uint8* Data;
	};

	struct FJournalStoreEntry
	{
		FIoChunkId ChunkId;
		FCacheEntry Entry;
		bool bValid;

		bool operator<(const FJournalStoreEntry& Other) const
		{
			return ChunkId < Other.ChunkId;
		}
	};

	enum class EJournalPageResult
	{
		Ok,
		EntryAlreadyExists,
		PageFull,
		EntryNotFound
	};

	struct FJournalHeader
	{
		uint32 Version;
		int32 NumberOfChunkPages;
		int32 NumberOfChunkInfoPages;
	};

	struct FJournalPageDescriptor
	{
		uint32 Magic;
		EPageType Type;
		uint32 MaxEntryCount;
		uint32 MaxSize;
		uint32 Size;
	};

	class FJournalPageBase
	{
	public:
		FJournalPageBase(int32 InMaxEntryCount)
			: MaxEntryCount(InMaxEntryCount)
		{
		}

		virtual ~FJournalPageBase()
		{
		}

		[[nodiscard]] virtual bool Contains(const FIoChunkId&) const = 0;
		[[nodiscard]] virtual bool IsFull() const = 0;

		[[nodiscard]] virtual int32 GetPageMaxSize() const = 0;
		void SetFilePos(int64 FileCursor)
		{
			FilePos = FileCursor;
		}

		virtual bool Flush(IFileHandle* JournalFile) = 0;

	protected:
		int64 FilePos;
		int32 MaxEntryCount;
	};

	class FJournalChunkInfoPage : public FJournalPageBase
	{
	public:
		FJournalChunkInfoPage(int32 InMaxEntries);

		EJournalPageResult Add(const FIoChunkId& ChunkId, const FCacheChunkInfo& Entry);
		bool GetEntry(const FIoChunkId& ChunkId, FCacheChunkInfo& Info);
		bool Contains(const FIoChunkId& ChunkId) const override;
		bool IsFull() const override 
		{
			return Entries.Num() == MaxEntryCount;
		}

		void Invalidate(const FIoChunkId& ChunkId);
		void InvalidateAll();

		int32 GetPageMaxSize() const override
		{
			return MaxEntryCount * sizeof(FChunkInfoEntry);
		}
		
		bool Flush(IFileHandle* JournalFile) override;

		struct FChunkInfoEntry
		{
			FIoChunkId ChunkId;
			FCacheChunkInfo ChunkInfo;
		};

		FJournalChunkInfoPage& operator<<(const TArray<FChunkInfoEntry>& InEntries);

	private:
		bool bDirty = false;

		TMap<FIoChunkId, FCacheChunkInfo> Entries;
	};

	class FJournalChunkPage : public FJournalPageBase
	{
	public:
		FJournalChunkPage(int32 InMaxEntries);

		EJournalPageResult Add(const FIoChunkId& ChunkId, const FCacheEntry& Entry);
		bool GetEntry(const FIoChunkId& ChunkId, const uint64 ChunkOffset, const uint64 ChunkSize, FCacheEntry& OutEntry);
		bool Contains(const FIoChunkId& ChunkId) const override
		{
			return ChunkMap.Contains(ChunkId);
		}

		void IterateChunkIds(TFunctionRef<void(const FIoChunkId& ChunkId)> Callback);
		void IterateCacheEntriesForChunkId(const FIoChunkId& ChunkId, TFunctionRef<void(const FCacheEntry& Entry)> Callback);
		void IterateCacheEntries(TFunctionRef<void(const FIoChunkId& ChunkId, const FCacheEntry& Entry)> Callback);

		bool IsFull() const override
		{
			return Entries.Num() == MaxEntryCount;
		}

		bool Flush(IFileHandle* JournalFile) override;

		int32 GetPageMaxSize() const override
		{
			return MaxEntryCount * Entries.GetTypeSize();
		}

		int32 GetEntrySize() const
		{
			return Entries.GetTypeSize();
		}

		void Invalidate(const FIoChunkId& ChunkId);
		void InvalidateAll();

		FJournalChunkPage& operator<<(TArray<FJournalStoreEntry>&& InEntries);

	private:
		using FIntervalMap = TMap<TInterval<uint64>, int32>;
		TMap<FIoChunkId, FIntervalMap> ChunkMap;
		TArray<FJournalStoreEntry> Entries;
		bool bDirty = false;
		bool bContainsInvalidEntries = false;
	};

	class FCacheJournalSectioned : public ICacheJournal
	{
	public:

		FCacheJournalSectioned(FStringView JournalPath);
		virtual ~FCacheJournalSectioned() override = default;

		virtual void Flush() override;
		virtual void InvalidateAll() override;
		virtual void Invalidate(const FIoChunkId& ChunkId) override;

		virtual bool SetChunkInfo(const FIoChunkId& ChunkId, const FModHash* OptModHash, const int64* OptRawSize, const int32* OptRawBlockSize) override;
		virtual bool TryGetChunkInfo(const FIoChunkId& ChunkId, FCacheChunkInfo& OutChunkInfo) override;

		virtual bool AddEntry(const FIoChunkId& ChunkId, const FCacheEntry& Entry) override;
		virtual bool TryGetEntry(const FIoChunkId& ChunkId, const uint64 ChunkOffset, const uint64 ChunkSize, FCacheEntry& OutEntry) override;

		virtual void IterateChunkIds(TFunctionRef<void(const FIoChunkId& ChunkId)> Callback) override;
		virtual void IterateCacheEntriesForChunkId(const FIoChunkId& ChunkId, TFunctionRef<void(const FCacheEntry& Entry)> Callback) override;
		virtual void IterateCacheEntries(TFunctionRef<void(const FIoChunkId& ChunkId, const FCacheEntry& Entry)> Callback) override;

		virtual TArray<FIoChunkId> ApplyLatestServerChunkInfo(const TArray<FLatestServerChunkInfo>& ServerChunkInfoArray) override;

	private:
		void LoadCacheJournal(FStringView JournalPath);

		FJournalChunkInfoPage* FindAddChunkInfoPage(const FIoChunkId& ChunkId);
		FJournalChunkPage* FindChunkPage(const FIoChunkId& ChunkId);

		int32 ReserveNextJournalFilePos(int32 PageSize)
		{
			int32 CurrentJournalPos = NextAvailableJournalPos;
			NextAvailableJournalPos += sizeof(FJournalPageDescriptor) + PageSize;
			return CurrentJournalPos;
		}

	private:
		FString JournalFilePath;
		uint32 JournalSectionCursor = sizeof(FJournalHeader);
		TUniquePtr<IFileHandle> JournalFileHandle;
		uint32 NextAvailableJournalPos = sizeof(FJournalHeader);

		bool bPagesModified = false;

		using FEntryIntervalMap = TMap<TInterval<uint64>, FCacheEntry>;

		TArray<FJournalChunkPage> ChunkPages;
		TArray<FJournalChunkInfoPage> ChunkInfoPages;
		FJournalChunkPage* CurrentChunkPage = nullptr;

		FCriticalSection CriticalSection;
	};

}

#endif // !UE_BUILD_SHIPPING