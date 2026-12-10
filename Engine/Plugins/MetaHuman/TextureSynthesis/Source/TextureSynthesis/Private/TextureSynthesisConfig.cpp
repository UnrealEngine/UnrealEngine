// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesisConfig.h"

#include "Async/ParallelFor.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProcessConfig.h"
#include "ResourceSource.h"
#include "Serialization/Archive.h"
#include "Tasks/Task.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "TextureModel.h"
#include "TextureSynthesisConfigPrivate.h"
#include "TextureSynthesisLog.h"
#include "TextureSynthesisModel.h"
#include "TextureSynthesisSettings.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/PackageReload.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

#if WITH_EDITOR
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextureSynthesisConfig)

#define LOCTEXT_NAMESPACE "TextureSynthesisConfig"

namespace UE::TextureSynthesis::ConfigPrivate
{
/** Oodle pays for an entry when it saves at least 1/16 of the file; below that, the decode on every model load buys too little. */
constexpr int64 MinSavedFraction = 16;

/**
 * Kraken at Optimal2: about 8 % smaller than Kraken Normal (FCompression's COMPRESS_BiasMemory, the encoding of assets
 * saved before), and it decodes as fast.
 */
constexpr FOodleDataCompression::ECompressor EntryCompressor = FOodleDataCompression::ECompressor::Kraken;
constexpr FOodleDataCompression::ECompressionLevel EntryCompressionLevel = FOodleDataCompression::ECompressionLevel::Optimal2;

/**
 * Files larger than this are stored as OodleChunks of EntryChunkSize, so that a read decompresses them on several
 * threads: a 120 MB file then decompresses in a tenth of the time of one stream, for 0.2 % more stored bytes. Smaller
 * chunks decompress no faster and cost more bytes (1 MiB chunks: 0.7 %).
 */
constexpr int64 ChunkedEntryMinSize = 8 * 1024 * 1024;
constexpr int32 EntryChunkSize = 4 * 1024 * 1024;

double ToMiB(int64 Bytes)
{
	return static_cast<double>(Bytes) / (1024.0 * 1024.0);
}

/** The number of chunks of an OodleChunks entry. */
int64 GetNumChunks(int64 RawSize, int32 ChunkSize)
{
	return ChunkSize > 0 ? (RawSize + ChunkSize - 1) / ChunkSize : 0;
}

/** Compresses Size bytes into one Oodle stream at the entry level; empty when Oodle fails. */
TArray<uint8> CompressStream(const uint8* Bytes, int64 Size)
{
	TArray<uint8> Compressed;
	const int64 Bound = FOodleDataCompression::CompressedBufferSizeNeeded(Size);
	if (Bound > 0 && Bound <= MAX_int32)
	{
		Compressed.SetNumUninitialized(static_cast<int32>(Bound));
		const int64 CompressedSize = FOodleDataCompression::Compress(Compressed.GetData(), Bound, Bytes, Size, EntryCompressor, EntryCompressionLevel);
		Compressed.SetNum(static_cast<int32>(FMath::Clamp<int64>(CompressedSize, 0, Bound)), EAllowShrinking::Yes);
	}
	return Compressed;
}

/**
 * Sets the compression, sizes and CRC of Entry for the file's bytes Raw and gives its stored bytes: one Oodle stream, or
 * OodleChunks for a large file, or the bytes as they are when Oodle saves less than 1/16. Any thread; large files compress
 * their chunks in parallel. The result depends only on Raw, so importing the same files always gives the same asset.
 */
TArray<uint8> EncodeEntry(TArray<uint8>&& Raw, FTextureSynthesisConfigEntry& Entry)
{
	Entry.RawSize = Raw.Num();
	Entry.Compression = ETextureSynthesisEntryCompression::None;
	Entry.ChunkSize = 0;
	Entry.ChunkStoredSizes.Reset();
	Entry.ChunkCrc32s.Reset();
	const int64 MaxStored = FMath::Min<int64>(Raw.Num() - Raw.Num() / MinSavedFraction, Raw.Num() - 1);
	TArray<uint8> Stored;
	if (Raw.Num() > ChunkedEntryMinSize)
	{
		const int32 ChunkSize = EntryChunkSize;
		const int32 NumChunks = static_cast<int32>(GetNumChunks(Raw.Num(), ChunkSize));
		TArray<TArray<uint8>> Chunks;
		Chunks.SetNum(NumChunks);
		ParallelFor(NumChunks, [&Raw, &Chunks, ChunkSize](int32 Index)
		{
			const int64 Begin = static_cast<int64>(Index) * ChunkSize;
			Chunks[Index] = CompressStream(Raw.GetData() + Begin, FMath::Min<int64>(ChunkSize, Raw.Num() - Begin));
		});
		int64 Total = 0;
		bool bAllCompressed = true;
		for (const TArray<uint8>& Chunk : Chunks)
		{
			Total += Chunk.Num();
			bAllCompressed &= !Chunk.IsEmpty();
		}
		if (bAllCompressed && Total <= MaxStored)
		{
			Stored.Reserve(static_cast<int32>(Total));
			Entry.ChunkStoredSizes.Reserve(NumChunks);
			Entry.ChunkCrc32s.Reserve(NumChunks);
			for (const TArray<uint8>& Chunk : Chunks)
			{
				Stored.Append(Chunk);
				Entry.ChunkStoredSizes.Add(Chunk.Num());
				Entry.ChunkCrc32s.Add(FCrc::MemCrc32(Chunk.GetData(), Chunk.Num()));
			}
			Entry.ChunkSize = ChunkSize;
			Entry.Compression = ETextureSynthesisEntryCompression::OodleChunks;
		}
	}
	else if (Raw.Num() > 0)
	{
		Stored = CompressStream(Raw.GetData(), Raw.Num());
		if (!Stored.IsEmpty() && Stored.Num() <= MaxStored)
		{
			Entry.Compression = ETextureSynthesisEntryCompression::Oodle;
		}
	}
	if (Entry.Compression == ETextureSynthesisEntryCompression::None)
	{
		Stored = MoveTemp(Raw);
	}
	Entry.StoredSize = Stored.Num();
	Entry.Crc32 = FCrc::MemCrc32(Stored.GetData(), Stored.Num());
	return Stored;
}

/** Checks the CRC of an entry's stored bytes and gives the file's bytes; OutBytes is empty on failure. Description names the asset for messages. */
bool DecodeEntry(const FTextureSynthesisConfigEntry& Entry, TArray<uint8>&& Stored, const FString& Description, TArray<uint8>& OutBytes, FString& OutError)
{
	// Empty on every failure, as IResourceSource::Read promises.
	OutBytes.Reset();
	if (Stored.Num() != Entry.StoredSize)
	{
		OutError = FString::Printf(TEXT("%s: entry %s holds %d stored bytes, the table says %lld."), *Description, *Entry.Path, Stored.Num(), Entry.StoredSize);
		return false;
	}
	// An OodleChunks entry checks the CRC of each chunk on the thread that decompresses it, below: one CRC of the whole
	// entry on this thread would take as long as decompressing every chunk.
	const bool bChunked = Entry.Compression == ETextureSynthesisEntryCompression::OodleChunks;
	const uint32 Crc = bChunked ? Entry.Crc32 : FCrc::MemCrc32(Stored.GetData(), Stored.Num());
	if (Crc != Entry.Crc32)
	{
		OutError = FString::Printf(TEXT("%s: entry %s is damaged (CRC32 %08x, the table says %08x)."), *Description, *Entry.Path, Crc, Entry.Crc32);
		return false;
	}
	if (Entry.Compression == ETextureSynthesisEntryCompression::None)
	{
		OutBytes = MoveTemp(Stored);
		return true;
	}
	if (Entry.RawSize < 0 || Entry.RawSize > MAX_int32)
	{
		OutError = FString::Printf(TEXT("%s: entry %s has %lld bytes, more than a reader takes."), *Description, *Entry.Path, Entry.RawSize);
		return false;
	}
	OutBytes.SetNumUninitialized(static_cast<int32>(Entry.RawSize));
	bool bDecoded = false;
	if (Entry.Compression == ETextureSynthesisEntryCompression::Oodle)
	{
		bDecoded = FOodleDataCompression::Decompress(OutBytes.GetData(), Entry.RawSize, Stored.GetData(), Stored.Num());
	}
	else if (bChunked)
	{
		// The table is checked before any chunk decodes: every chunk must lie inside the stored bytes.
		const int64 NumChunks = GetNumChunks(Entry.RawSize, Entry.ChunkSize);
		int64 Total = 0;
		bool bValidTable = NumChunks > 0 && NumChunks == Entry.ChunkStoredSizes.Num() && NumChunks == Entry.ChunkCrc32s.Num();
		for (int32 Index = 0; bValidTable && Index < Entry.ChunkStoredSizes.Num(); ++Index)
		{
			bValidTable = Entry.ChunkStoredSizes[Index] > 0;
			Total += Entry.ChunkStoredSizes[Index];
		}
		if (!bValidTable || Total != Stored.Num())
		{
			OutBytes.Reset();
			OutError = FString::Printf(TEXT("%s: entry %s has an invalid chunk table (%d chunks of %d bytes for %lld bytes, %lld of %d stored bytes)."), *Description, *Entry.Path,
				Entry.ChunkStoredSizes.Num(), Entry.ChunkSize, Entry.RawSize, Total, Stored.Num());
			return false;
		}
		TArray<int64> StoredOffsets;
		StoredOffsets.SetNumUninitialized(static_cast<int32>(NumChunks));
		int64 Offset = 0;
		for (int32 Index = 0; Index < NumChunks; ++Index)
		{
			StoredOffsets[Index] = Offset;
			Offset += Entry.ChunkStoredSizes[Index];
		}
		// The lowest damaged chunk, so that the message does not depend on the order the threads ran in.
		std::atomic<int32> FirstDamaged{MAX_int32};
		std::atomic<bool> bFailed{false};
		ParallelFor(static_cast<int32>(NumChunks), [&Entry, &Stored, &StoredOffsets, &OutBytes, &FirstDamaged, &bFailed](int32 Index)
		{
			const uint8* ChunkBytes = Stored.GetData() + StoredOffsets[Index];
			const int32 ChunkStored = Entry.ChunkStoredSizes[Index];
			if (FCrc::MemCrc32(ChunkBytes, ChunkStored) != Entry.ChunkCrc32s[Index])
			{
				for (int32 Seen = FirstDamaged.load(); Index < Seen && !FirstDamaged.compare_exchange_weak(Seen, Index);)
				{
				}
				return;
			}
			const int64 Begin = static_cast<int64>(Index) * Entry.ChunkSize;
			const int64 RawLength = FMath::Min<int64>(Entry.ChunkSize, Entry.RawSize - Begin);
			if (!FOodleDataCompression::Decompress(OutBytes.GetData() + Begin, RawLength, ChunkBytes, ChunkStored))
			{
				bFailed = true;
			}
		});
		if (FirstDamaged.load() != MAX_int32)
		{
			OutBytes.Reset();
			OutError = FString::Printf(TEXT("%s: entry %s is damaged (CRC32 of chunk %d of %lld does not match the table)."), *Description, *Entry.Path, FirstDamaged.load(), NumChunks);
			return false;
		}
		bDecoded = !bFailed;
	}
	else
	{
		OutBytes.Reset();
		OutError = FString::Printf(TEXT("%s: entry %s has the compression %d, which this build does not read."), *Description, *Entry.Path, static_cast<int32>(Entry.Compression));
		return false;
	}
	if (!bDecoded)
	{
		OutBytes.Reset();
		OutError = FString::Printf(TEXT("%s: entry %s does not decompress to %lld bytes."), *Description, *Entry.Path, Entry.RawSize);
		return false;
	}
	return true;
}

/** The entries by path and every folder that holds one, for Exists and Read. */
struct FEntryTable
{
	TMap<FString, FTextureSynthesisConfigEntry> ByPath;
	TSet<FString> Directories;

	explicit FEntryTable(TConstArrayView<FTextureSynthesisConfigEntry> Entries)
	{
		ByPath.Reserve(Entries.Num());
		for (const FTextureSynthesisConfigEntry& Entry : Entries)
		{
			ByPath.Add(Entry.Path, Entry);
			for (FString Directory = GetResourceDirectory(Entry.Path); !Directory.IsEmpty(); Directory = GetResourceDirectory(Directory))
			{
				Directories.Add(Directory);
			}
		}
	}

	bool Exists(const FString& RelativePath) const
	{
		return RelativePath.IsEmpty() || ByPath.Contains(RelativePath) || Directories.Contains(RelativePath);
	}

	TArray<FString> GetPaths() const
	{
		TArray<FString> Paths;
		ByPath.GenerateKeyArray(Paths);
		Paths.Sort();
		return Paths;
	}
};

/** The summary of a model's table for logs and descriptions: "model 1.3-F, 80 entries, 88.8 of 140.2 MiB stored". */
FString DescribeContent(const FString& ModelVersion, TConstArrayView<FTextureSynthesisConfigEntry> Entries)
{
	int64 Raw = 0;
	int64 Stored = 0;
	int32 Compressed = 0;
	for (const FTextureSynthesisConfigEntry& Entry : Entries)
	{
		Raw += Entry.RawSize;
		Stored += Entry.StoredSize;
		Compressed += Entry.Compression != ETextureSynthesisEntryCompression::None ? 1 : 0;
	}
	return FString::Printf(TEXT("model %s, %d entries (%d compressed), %.1f of %.1f MiB stored"), ModelVersion.IsEmpty() ? TEXT("unknown") : *ModelVersion,
		Entries.Num(), Compressed, ToMiB(Stored), ToMiB(Raw));
}

/** A read of FConfigAssetSource::StartRead: the task that decodes the entry. Destroying it waits for the task. */
class FConfigDecodeRequest final : public IResourceReadRequest
{
public:
	explicit FConfigDecodeRequest(UE::Tasks::FTask InDecode)
		: Decode(MoveTemp(InDecode))
	{
	}

	virtual ~FConfigDecodeRequest() override
	{
		Decode.Wait();
	}

private:
	UE::Tasks::FTask Decode;
};

/**
 * The resource source of one content of a TS config asset: a snapshot of its table. It reads the asset's payload, which
 * it keeps alive. Strong rather than weak, as the identity template's archive does: the asset must outlive the models
 * read from it, and resolving a weak pointer on a worker thread can fail during garbage collection.
 */
class FConfigAssetSource final : public IResourceSource
{
public:
	FConfigAssetSource(const UTextureSynthesisConfig& InAsset, uint32 InGeneration)
		: Asset(&InAsset)
		, AssetPath(InAsset.GetPathName())
		, Generation(InGeneration)
		, Table(InAsset.GetEntries())
		, Content(DescribeContent(InAsset.GetModelVersion(), InAsset.GetEntries()))
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return Table.Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		OutBytes.Reset();
		const FTextureSynthesisConfigEntry* Entry = Table.ByPath.Find(RelativePath);
		if (!Entry)
		{
			OutError = FString::Printf(TEXT("Config asset %s has no entry %s (%s)."), *AssetPath, *RelativePath, *Content);
			return false;
		}
		TArray<uint8> Stored;
		return Asset->ReadStoredBytes(*Entry, Generation, Stored, OutError)
			&& DecodeEntry(*Entry, MoveTemp(Stored), FString::Printf(TEXT("Config asset %s"), *AssetPath), OutBytes, OutError);
	}

	/**
	 * Reads the stored bytes on the calling thread, under the asset's locks as Read takes them (no lock is held across
	 * threads), and decodes them (the CRC check and the decompression, CPU only) in a task that then calls OnCompleted.
	 */
	virtual TUniquePtr<IResourceReadRequest> StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const override
	{
		OutBytes.Reset();
		const FTextureSynthesisConfigEntry* Entry = Table.ByPath.Find(RelativePath);
		if (!Entry)
		{
			OutError = FString::Printf(TEXT("Config asset %s has no entry %s (%s)."), *AssetPath, *RelativePath, *Content);
			OnCompleted(false);
			return nullptr;
		}
		TArray<uint8> Stored;
		if (!Asset->ReadStoredBytes(*Entry, Generation, Stored, OutError))
		{
			OnCompleted(false);
			return nullptr;
		}
		// The entry is copied: the task does not rely on the source outliving it.
		return MakeUnique<FConfigDecodeRequest>(UE::Tasks::Launch(TEXT("TextureSynthesis.Config.DecodeEntry"),
			[EntryCopy = *Entry, Stored = MoveTemp(Stored), Description = FString::Printf(TEXT("Config asset %s"), *AssetPath), &OutBytes, &OutError, OnCompleted = MoveTemp(OnCompleted)]() mutable
			{
				OnCompleted(DecodeEntry(EntryCopy, MoveTemp(Stored), Description, OutBytes, OutError));
			}));
	}

	virtual FString GetDescription() const override
	{
		return FString::Printf(TEXT("config asset %s (%s)"), *AssetPath, *Content);
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return FString::Printf(TEXT("%s:%s"), *AssetPath, *RelativePath);
	}

	virtual bool IsCurrent() const override
	{
		return Asset->ContentGeneration.load() == Generation;
	}

	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
	{
		OutPaths = Table.GetPaths();
		return true;
	}

	const FTextureSynthesisConfigEntry* FindEntry(const FString& RelativePath) const
	{
		return Table.ByPath.Find(RelativePath);
	}

private:
	TStrongObjectPtr<const UTextureSynthesisConfig> Asset;
	FString AssetPath;
	uint32 Generation = 0;
	FEntryTable Table;
	FString Content;
};

/** A source over a table and payload in memory: the content an import is about to write, so that it is checked as the asset will serve it. */
class FCandidateSource final : public IResourceSource
{
public:
	FCandidateSource(const FString& InDirectory, TConstArrayView<FTextureSynthesisConfigEntry> InEntries, const TArray64<uint8>& InPayload)
		: Directory(InDirectory)
		, Table(InEntries)
		, Payload(InPayload)
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return Table.Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		OutBytes.Reset();
		const FTextureSynthesisConfigEntry* Entry = Table.ByPath.Find(RelativePath);
		if (!Entry)
		{
			OutError = FString::Printf(TEXT("The import of %s has no file %s."), *Directory, *RelativePath);
			return false;
		}
		TArray<uint8> Stored(Payload.GetData() + Entry->Offset, static_cast<int32>(Entry->StoredSize));
		return DecodeEntry(*Entry, MoveTemp(Stored), FString::Printf(TEXT("Import of %s"), *Directory), OutBytes, OutError);
	}

	virtual FString GetDescription() const override
	{
		return FString::Printf(TEXT("import of %s"), *Directory);
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return Directory / RelativePath;
	}

	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
	{
		OutPaths = Table.GetPaths();
		return true;
	}

private:
	FString Directory;
	FEntryTable Table;
	const TArray64<uint8>& Payload;
};

/** The default config asset of the texture synthesis settings, loaded once on the game thread and kept for the process. */
struct FDefaultConfig
{
	/** Never re-entered: under it a source is made (PayloadLock, a leaf), never the asset loaded. */
	UE::FMutex Lock;
	/** The setting the asset was loaded for. Written and read on the game thread only. */
	FSoftObjectPath Path;
	TStrongObjectPtr<const UTextureSynthesisConfig> Asset;
	TSharedPtr<const IResourceSource> Source;
};

FDefaultConfig& GetDefaultConfig()
{
	static FDefaultConfig Default;
	return Default;
}

/** The source of the default asset's current content, made again after an import. Default.Lock must be held. */
TSharedPtr<const IResourceSource> GetCurrentDefaultSource(FDefaultConfig& Default, FString& OutError)
{
	// The source is kept, so that every load of the default model shares one key, until an import replaces the content.
	if (!Default.Source.IsValid() || !Default.Source->IsCurrent())
	{
		Default.Source = Default.Asset->GetResourceSource(OutError);
	}
	return Default.Source;
}

TSharedPtr<const IResourceSource> ResolveDefaultConfigSource(FString& OutError)
{
	FDefaultConfig& Default = GetDefaultConfig();
	if (!IsInGameThread())
	{
		// The settings object and package loading belong to the game thread. Every Load of the game thread resolves the
		// asset, and the tasks that load later take it from here.
		UE::TUniqueLock ScopeLock(Default.Lock);
		if (!Default.Asset.IsValid())
		{
			OutError = TEXT("The default TS config asset of the texture synthesis settings is not loaded yet, and it loads on the game thread only. Resolve it there first "
				"(UE::TextureSynthesis::GetModelSource or FTextureModel::Load).");
			return nullptr;
		}
		return GetCurrentDefaultSource(Default, OutError);
	}

	const FSoftObjectPath Path = GetDefault<UTextureSynthesisSettings>()->DefaultConfig.ToSoftObjectPath();
	if (Path.IsNull())
	{
		OutError = TEXT("The DefaultConfig setting of [/Script/TextureSynthesis.TextureSynthesisSettings] (TextureSynthesis.ini) is empty. Set it to a TS config asset, or set the override to a Resources folder.");
		return nullptr;
	}
	bool bLoadNeeded = false;
	{
		UE::TUniqueLock ScopeLock(Default.Lock);
		bLoadNeeded = !Default.Asset.IsValid() || Default.Path != Path;
	}
	if (bLoadNeeded)
	{
		// Loaded without the lock, so that the tasks that ask for the default source meanwhile do not wait for the package.
		const UTextureSynthesisConfig* Loaded = Cast<UTextureSynthesisConfig>(Path.TryLoad());
		if (!Loaded)
		{
			OutError = FString::Printf(TEXT("The default TS config asset %s does not load, or is not a TS config asset."), *Path.ToString());
			return nullptr;
		}
		UE::TUniqueLock ScopeLock(Default.Lock);
		if (Default.Asset.Get() != Loaded)
		{
			Default.Asset.Reset(Loaded);
			Default.Source.Reset();
		}
		Default.Path = Path;
	}
	UE::TUniqueLock ScopeLock(Default.Lock);
	return GetCurrentDefaultSource(Default, OutError);
}

TSharedPtr<const IResourceSource> FindResolvedDefaultSource()
{
	if (!GetModelSourceOverride().IsEmpty())
	{
		FString Error;
		return GetDefaultResourceSource(Error);
	}
	FDefaultConfig& Default = GetDefaultConfig();
	UE::TUniqueLock ScopeLock(Default.Lock);
	if (!Default.Asset.IsValid())
	{
		return nullptr;
	}
	FString Error;
	return GetCurrentDefaultSource(Default, Error);
}

void ResetDefaultConfig()
{
	FDefaultConfig& Default = GetDefaultConfig();
	UE::TUniqueLock ScopeLock(Default.Lock);
	Default.Source.Reset();
	Default.Asset.Reset();
	Default.Path.Reset();
}

/** The private state of a config asset that the package reload handler changes. */
struct FConfigContentAccess
{
	/** Makes every source of the asset's content stale, as a re-import does, without changing the content. */
	static void MarkContentReplaced(UTextureSynthesisConfig& Config)
	{
		UE::TUniqueLock Lock(Config.PayloadLock);
		++Config.ContentGeneration;
		Config.CurrentSource.Reset();
	}
};

/**
 * Called after the content of a config asset changed (import, Clear, or a load into a live object): the shared models
 * and lighting presets of the old content are not used any more, so the next load reads the new content. Returns the
 * number of shared models dropped. Not under PayloadLock: it asks every shared source whether it is current.
 */
int32 DropCachesOfOldContent()
{
	ClearLayoutLightingPresets();
	return FTextureModel::DropStaleSharedModels();
}

void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
{
	// Before the fix-up: the TStrongObjectPtr of the default config and of the sources are no UPROPERTY, so the reload does
	// not repoint them; the old object stays alive while a source holds it.
	if (Phase != EPackageReloadPhase::PrePackageFixup || !Event)
	{
		return;
	}
	int32 NumReplaced = 0;
	for (const TPair<UObject*, UObject*>& Repointed : Event->GetRepointedObjects())
	{
		UTextureSynthesisConfig* Old = Cast<UTextureSynthesisConfig>(Repointed.Key);
		if (!Old || Old == Repointed.Value)
		{
			continue;
		}
		FConfigContentAccess::MarkContentReplaced(*Old);
		FDefaultConfig& Default = GetDefaultConfig();
		{
			UE::TUniqueLock ScopeLock(Default.Lock);
			if (Default.Asset.Get() == Old)
			{
				// The next game-thread resolve loads the setting's path again, which is the new object.
				Default.Source.Reset();
				Default.Asset.Reset();
				Default.Path.Reset();
			}
		}
		UE_LOGF(LogTextureSynthesis, Log, "TS config asset %ls was reloaded: the sources of the old object are stale", *Old->GetPathName());
		++NumReplaced;
	}
	if (NumReplaced > 0)
	{
		DropCachesOfOldContent();
	}
}

#if WITH_EDITOR
/** Shows a folder picker that starts in, and then remembers, the last folder of its kind. */
bool PickDirectory(const FString& Title, FString& InOutLastDirectory, FString& OutDirectory)
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return false;
	}
	const void* ParentWindow = FSlateApplication::IsInitialized() ? FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr) : nullptr;
	if (!DesktopPlatform->OpenDirectoryDialog(ParentWindow, Title, InOutLastDirectory, OutDirectory))
	{
		return false;
	}
	InOutLastDirectory = OutDirectory;
	return true;
}
#endif
}

namespace UE::TextureSynthesis
{
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
void Tests::ResetDefaultConfig()
{
	ConfigPrivate::ResetDefaultConfig();
}

TArray<uint8> Tests::EncodeConfigEntryForTests(TArray<uint8>&& Raw, FTextureSynthesisConfigEntry& InOutEntry)
{
	return ConfigPrivate::EncodeEntry(MoveTemp(Raw), InOutEntry);
}

bool Tests::DecodeConfigEntryForTests(const FTextureSynthesisConfigEntry& Entry, TArray<uint8>&& Stored, TArray<uint8>& OutBytes, FString& OutError)
{
	return ConfigPrivate::DecodeEntry(Entry, MoveTemp(Stored), TEXT("Test asset"), OutBytes, OutError);
}

bool Tests::IsDefaultConfigResolved()
{
	ConfigPrivate::FDefaultConfig& Default = ConfigPrivate::GetDefaultConfig();
	UE::TUniqueLock ScopeLock(Default.Lock);
	return Default.Asset.IsValid();
}
#endif

TSharedPtr<const IResourceSource> GetModelSource(const UTextureSynthesisConfig* Config, FString& OutError)
{
	// The override wins over any asset, as in the default load order, so that a developer's loose folder applies to every
	// host; a null config is the default asset.
	if (!Config || !GetModelSourceOverride().IsEmpty())
	{
		return GetDefaultResourceSource(OutError);
	}
	return Config->GetResourceSource(OutError);
}
}

TSharedPtr<const UE::TextureSynthesis::IResourceSource> UTextureSynthesisConfig::GetResourceSource(FString& OutError) const
{
	using namespace UE::TextureSynthesis::ConfigPrivate;
	TSharedPtr<const FConfigAssetSource> Source;
	{
		UE::TUniqueLock Lock(PayloadLock);
		Source = CurrentSource.Pin();
		if (Source.IsValid())
		{
			return Source;
		}
		if (Entries.IsEmpty())
		{
			OutError = FString::Printf(TEXT("The TS config asset %s holds no model files. Import a Resources folder into it (Import Model Directory...)."), *GetPathName());
			return nullptr;
		}
		Source = MakeShared<FConfigAssetSource>(*this, ContentGeneration.load());
		CurrentSource = Source;
	}
	// The source's snapshot: the table may be replaced by the game thread as soon as the lock is released.
	UE_LOGF(LogTextureSynthesis, Log, "TS config asset: model source made: %ls", *Source->GetDescription());
	return Source;
}

bool UTextureSynthesisConfig::ReadStoredBytes(const FTextureSynthesisConfigEntry& Entry, uint32 Generation, TArray<uint8>& OutStored, FString& OutError) const
{
	const auto FailStale = [this, &Entry, &OutStored, &OutError]()
	{
		OutStored.Reset();
		OutError = FString::Printf(TEXT("Config asset %s: entry %s is not read, because the asset was imported again, cleared or reloaded after the model was loaded. Load the model again."),
			*GetPathName(), *Entry.Path);
		return false;
	};
	const int64 Size = Entry.StoredSize;
	// Taken before PayloadLock and held across the read from disk, so that a save does not replace the file meanwhile.
	UE::TSharedLock DiskReadLock(DiskReadsLock);
	TUniquePtr<IBulkDataIORequest> Request;
	{
		UE::TUniqueLock Lock(PayloadLock);
		if (Generation != ContentGeneration.load())
		{
			return FailStale();
		}
		if (Entry.Offset < 0 || Size < 0 || Size > MAX_int32 || Entry.Offset > Payload.GetBulkDataSize() - Size)
		{
			OutError = FString::Printf(TEXT("Config asset %s: entry %s (offset %lld, %lld bytes) lies outside the %lld byte payload."), *GetPathName(), *Entry.Path, Entry.Offset,
				Size, Payload.GetBulkDataSize());
			return false;
		}
		OutStored.SetNumUninitialized(static_cast<int32>(Size));
		if (Size == 0)
		{
			return true;
		}

		// In memory, as after an import: there is no saved payload to stream from yet.
		if (Payload.IsBulkDataLoaded())
		{
			const uint8* Bytes = static_cast<const uint8*>(Payload.LockReadOnly());
			if (Bytes)
			{
				FMemory::Memcpy(OutStored.GetData(), Bytes + Entry.Offset, Size);
			}
			Payload.Unlock();
			if (!Bytes)
			{
				OutStored.Reset();
				OutError = FString::Printf(TEXT("Config asset %s: the payload of entry %s is not readable."), *GetPathName(), *Entry.Path);
				return false;
			}
			return true;
		}

		// Loaded from disk: read only this entry's range, so a model load does not hold the whole payload twice. The request
		// copies the payload's location, so it stays valid when the payload is replaced while it reads.
		FBulkDataIoCompletionCallback* NoCallback = nullptr;
		Request.Reset(Payload.CreateStreamingRequest(Entry.Offset, Size, AIOP_Normal, NoCallback, OutStored.GetData()));
	}
	// GetSize() reports -1 unless the read succeeded.
	const bool bRead = Request.IsValid() && Request->WaitCompletion() && Request->GetSize() == Size;
	Request.Reset();
	if (!bRead)
	{
		OutStored.Reset();
		OutError = FString::Printf(TEXT("Config asset %s: reading the %lld stored bytes of entry %s at offset %lld failed."), *GetPathName(), Size, *Entry.Path, Entry.Offset);
		return false;
	}
	// An import, Clear or package reload during the read replaced the content, so the bytes may be of the old one.
	if (Generation != ContentGeneration.load())
	{
		return FailStale();
	}
	return true;
}

TArray<FTextureSynthesisOutputInfo> UTextureSynthesisConfig::GetOutputs() const
{
	return GetOutputs(FConstStructView());
}

bool UTextureSynthesisConfig::CheckOptions(FConstStructView Options, FString& OutError) const
{
	const UScriptStruct* OptionsStruct = GetOptionsStruct();
	if (Options.IsValid() && Options.GetScriptStruct() != OptionsStruct)
	{
		OutError = FString::Printf(TEXT("the model options are %s, but the model %s takes %s"), *Options.GetScriptStruct()->GetName(), *GetPathName(),
			OptionsStruct ? *OptionsStruct->GetName() : TEXT("none"));
		return false;
	}
	return true;
}

FString UTextureSynthesisConfig::GetInstalledModelVersion(FConstStructView Options, FString& OutError) const
{
	check(IsInGameThread());
	const TSharedPtr<const UE::TextureSynthesis::IResourceSource> Source = UE::TextureSynthesis::GetModelSource(this, OutError);
	if (!Source.IsValid() || !CheckOptions(Options, OutError))
	{
		return FString();
	}
	const TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> Model = CreateModel();
	if (!Model.IsValid())
	{
		OutError = FString::Printf(TEXT("the TS config asset %s creates no model"), *GetPathName());
		return FString();
	}
	FString Version;
	return Model->ReadContentVersion(Source.ToSharedRef(), Version, OutError) ? Version : FString();
}

TArray<FName> UTextureSynthesisConfig::GetOutputNames() const
{
	return GetOutputNames(GetOutputsEnum());
}

TArray<FName> UTextureSynthesisConfig::GetOutputNames(const UEnum* OutputsEnum)
{
	TArray<FName> Names;
	if (!OutputsEnum)
	{
		return Names;
	}
	const int32 NumEntries = OutputsEnum->ContainsExistingMax() ? OutputsEnum->NumEnums() - 1 : OutputsEnum->NumEnums();
	for (int32 Index = 0; Index < NumEntries; ++Index)
	{
		const FString Name = OutputsEnum->GetNameStringByIndex(Index);
		// Named so by the MetaHuman enums (Count UMETA(Hidden)); a build without metadata cannot see the Hidden.
		if (Name == TEXT("MAX") || Name == TEXT("Count"))
		{
			continue;
		}
#if WITH_METADATA
		if (OutputsEnum->HasMetaData(TEXT("Hidden"), Index))
		{
			continue;
		}
#endif
		Names.Add(FName(Name));
	}
	return Names;
}

const FPrimaryAssetType UTextureSynthesisConfig::PrimaryAssetType(TEXT("TextureSynthesisConfig"));

FPrimaryAssetId UTextureSynthesisConfig::GetPrimaryAssetId() const
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return FPrimaryAssetId();
	}
	return FPrimaryAssetId(PrimaryAssetType, GetFName());
}

void UTextureSynthesisConfig::PostInitProperties()
{
	Super::PostInitProperties();
	ClearFlags(RF_Transactional);
}

void UTextureSynthesisConfig::PostLoad()
{
	Super::PostLoad();
	ClearFlags(RF_Transactional);
}

void UTextureSynthesisConfig::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);
	// The save then detaches the payload from the file (FBulkData::DetachFromArchive) and rewrites its state without
	// these locks; once resident, the readers only copy from memory, which that does not change.
	UE::TUniqueLock DiskReadsExclusive(DiskReadsLock);
	UE::TUniqueLock Lock(PayloadLock);
	Payload.ForceBulkDataResident();
}

void UTextureSynthesisConfig::Serialize(FArchive& Ar)
{
	if (!Ar.IsLoading())
	{
		// The table is only read: the game thread, which runs this, is its only writer.
		Super::Serialize(Ar);
	}
	bool bReplacedLiveContent = false;
	{
		UE::TUniqueLock Lock(PayloadLock);
		if (Ar.IsLoading())
		{
			// The table, the payload and the generation change in one step, so that no source is made of the new table with
			// the old generation.
			Super::Serialize(Ar);
		}
		if (Ar.IsSaving())
		{
			// Ranged reads index the stored bytes in a payload that is not loaded with the export. The entries are compressed
			// one by one already, so the payload is not compressed again as a whole.
			Payload.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
			Payload.ClearBulkDataFlags(BULKDATA_SerializeCompressed);
		}
		Payload.Serialize(Ar, this);
		if (Ar.IsLoading())
		{
			// A load into an object that is already live (a package reload) replaces the table and the payload: the
			// sources made earlier must not read the new bytes at their old offsets.
			bReplacedLiveContent = CurrentSource.IsValid();
			++ContentGeneration;
			CurrentSource.Reset();
		}
	}
	if (bReplacedLiveContent)
	{
		UE::TextureSynthesis::ConfigPrivate::DropCachesOfOldContent();
	}
}

void UTextureSynthesisConfig::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	UE::TUniqueLock Lock(PayloadLock);
	if (Payload.IsBulkDataLoaded())
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(Payload.GetBulkDataSize());
	}
}

#if WITH_EDITOR
void UTextureSynthesisConfig::PickAndImportModelDirectory()
{
	// Canceling the dialog leaves the model as it is.
	static FString LastDirectory = UE::TextureSynthesis::GetPluginResourcesDirectory();
	FString Directory;
	if (!UE::TextureSynthesis::ConfigPrivate::PickDirectory(LOCTEXT("PickImportDirectory", "Choose the Resources folder of the texture synthesis model").ToString(),
		LastDirectory, Directory))
	{
		return;
	}
	// The import is not undoable (an undo record would hold the whole payload), so replacing a model asks first.
	if (!Entries.IsEmpty()
		&& FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, FText::Format(LOCTEXT("ConfirmReplaceModel",
			"Replace the {0} model files of {1} with the files of {2}?\n\nThis cannot be undone; revert the package to get the current model back."),
			FText::AsNumber(Entries.Num()), FText::FromString(GetPathName()), FText::FromString(Directory))) != EAppReturnType::Yes)
	{
		return;
	}
	ImportModelDirectory(Directory);
}

void UTextureSynthesisConfig::PickAndExportModelDirectory()
{
	static FString LastDirectory = FPaths::ProjectSavedDir();
	FString Directory;
	if (UE::TextureSynthesis::ConfigPrivate::PickDirectory(LOCTEXT("PickExportDirectory", "Choose the folder to export the model files into").ToString(), LastDirectory,
		Directory))
	{
		ExportModelDirectory(Directory);
	}
}

void UTextureSynthesisConfig::ConfirmAndClear()
{
	// Clear is not undoable (an undo record would hold the whole payload), so the button asks first.
	if (Entries.IsEmpty()
		|| FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, FText::Format(LOCTEXT("ConfirmClear",
			"Remove every model file from {0}?\n\nThis cannot be undone; revert the package to get the model back."), FText::FromString(GetPathName())))
			== EAppReturnType::Yes)
	{
		Clear();
	}
}

bool UTextureSynthesisConfig::ImportModelDirectory(const FString& Directory)
{
	FString Error;
	if (!ImportModel(Directory, Error))
	{
		UE_LOGF(LogTextureSynthesis, Error, "TS config asset %ls: import of %ls failed, the asset is unchanged: %ls", *GetPathName(), *Directory, *Error);
		return false;
	}
	return true;
}

bool UTextureSynthesisConfig::ExportModelDirectory(const FString& Directory) const
{
	FString Error;
	if (!ExportModel(Directory, Error))
	{
		UE_LOGF(LogTextureSynthesis, Error, "TS config asset %ls: export to %ls failed: %ls", *GetPathName(), *Directory, *Error);
		return false;
	}
	return true;
}

bool UTextureSynthesisConfig::ImportModel(const FString& Directory, FString& OutError)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::ConfigPrivate;
	const double StartTime = FPlatformTime::Seconds();

	// Checked before resolving: an empty path would resolve to the working directory and import everything under it.
	if (Directory.IsEmpty())
	{
		OutError = TEXT("The folder path is empty.");
		return false;
	}
	FString Root = FPaths::ConvertRelativePathToFull(Directory);
	FPaths::NormalizeDirectoryName(Root);
	if (!IFileManager::Get().DirectoryExists(*Root))
	{
		OutError = FString::Printf(TEXT("%s is not a folder."), *Root);
		return false;
	}
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), /*Files*/ true, /*Directories*/ false);
	if (Files.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s holds no files."), *Root);
		return false;
	}
	// Sorted so that importing the same files always gives the same asset.
	Files.Sort();

	// Everything is built aside and checked before the asset changes, so that a failure leaves it as it was. Every file
	// of the folder is taken, also the READMEs that no reader reads, so that an export gives the folder back.
	TArray<FTextureSynthesisConfigEntry> NewEntries;
	NewEntries.SetNum(Files.Num());
	TArray<TArray<uint8>> Stored;
	Stored.SetNum(Files.Num());
	TArray<FString> Errors;
	Errors.SetNum(Files.Num());
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		FString RelativePath = Files[Index];
		FPaths::NormalizeFilename(RelativePath);
		if (!RelativePath.RemoveFromStart(Root + TEXT("/")))
		{
			OutError = FString::Printf(TEXT("%s lies outside the imported folder %s."), *Files[Index], *Root);
			return false;
		}
		NewEntries[Index].Path = MoveTemp(RelativePath);
	}
	ParallelFor(Files.Num(), [&Files, &NewEntries, &Stored, &Errors](int32 Index)
	{
		FTextureSynthesisConfigEntry& Entry = NewEntries[Index];
		TArray<uint8> Raw;
		if (!FFileHelper::LoadFileToArray(Raw, *Files[Index], FILEREAD_Silent))
		{
			Errors[Index] = FString::Printf(TEXT("Cannot read %s."), *Files[Index]);
			return;
		}
		Stored[Index] = EncodeEntry(MoveTemp(Raw), Entry);
	});
	for (const FString& Error : Errors)
	{
		if (!Error.IsEmpty())
		{
			OutError = Error;
			return false;
		}
	}

	TArray64<uint8> NewPayload;
	int64 PayloadSize = 0;
	int64 NewRawSize = 0;
	for (FTextureSynthesisConfigEntry& Entry : NewEntries)
	{
		Entry.Offset = PayloadSize;
		PayloadSize += Entry.StoredSize;
		NewRawSize += Entry.RawSize;
	}
	// Keeps the payload within the 32-bit sizes of the ranged reads.
	if (PayloadSize > MAX_int32)
	{
		OutError = FString::Printf(TEXT("%s stores %lld bytes, more than the 2 GiB a TS config asset holds."), *Root, PayloadSize);
		return false;
	}
	NewPayload.SetNumUninitialized(PayloadSize);
	for (int32 Index = 0; Index < NewEntries.Num(); ++Index)
	{
		FMemory::Memcpy(NewPayload.GetData() + NewEntries[Index].Offset, Stored[Index].GetData(), Stored[Index].Num());
	}
	Stored.Empty();
	const double PackedTime = FPlatformTime::Seconds();

	// The check reads the new content as the asset will serve it, through its decompression and CRC checks. It runs
	// without PayloadLock: the readers it calls may resolve the default model, which reads this asset when it is the default.
	FString Error;
	FString NewModelVersion;
	FInstancedStruct NewModelInfo;
	if (!ValidateModel(FCandidateSource(Root, NewEntries, NewPayload), NewModelVersion, NewModelInfo, Error))
	{
		OutError = FString::Printf(TEXT("The model in %s is not valid: %s"), *Root, *Error);
		return false;
	}
	const double ValidatedTime = FPlatformTime::Seconds();

	{
		UE::TUniqueLock Lock(PayloadLock);
		// Removing first frees the old payload and stops Lock from loading it from disk only to overwrite it.
		Payload.RemoveBulkData();
		Payload.Lock(LOCK_READ_WRITE);
		uint8* PayloadBytes = static_cast<uint8*>(Payload.Realloc(PayloadSize));
		FMemory::Memcpy(PayloadBytes, NewPayload.GetData(), PayloadSize);
		Payload.Unlock();
		Entries = MoveTemp(NewEntries);
		NumEntries = Entries.Num();
		RawSize = NewRawSize;
		StoredSize = PayloadSize;
		ModelVersion = MoveTemp(NewModelVersion);
		++ContentGeneration;
		CurrentSource.Reset();
	}
	SetModelInfo(FConstStructView(NewModelInfo));
	MarkPackageDirty();

	// The models and lighting presets of the process that were read from the old content are not used any more: the next
	// load reads this one.
	const int32 Dropped = DropCachesOfOldContent();
	UE_LOGF(LogTextureSynthesis, Display, "TS config asset %ls: imported %ls from %ls in %.2f s (compress %.2f s, check %.2f s); %d shared model(s) of the old content dropped",
		*GetPathName(), *DescribeContent(ModelVersion, Entries), *Root, FPlatformTime::Seconds() - StartTime, PackedTime - StartTime, ValidatedTime - PackedTime, Dropped);
	return true;
}

bool UTextureSynthesisConfig::ExportModel(const FString& Directory, FString& OutError) const
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::ConfigPrivate;

	// Checked before resolving: an empty path would resolve to the working directory.
	if (Directory.IsEmpty())
	{
		OutError = TEXT("The folder path is empty.");
		return false;
	}
	FString Root = FPaths::ConvertRelativePathToFull(Directory);
	FPaths::NormalizeDirectoryName(Root);

	// Read through the source, so that the export gives exactly what a model load reads, with the same checks.
	const TSharedPtr<const IResourceSource> Source = GetResourceSource(OutError);
	if (!Source.IsValid())
	{
		return false;
	}
	TArray<FString> Paths;
	if (!Source->GetFilePaths(Paths, OutError))
	{
		return false;
	}
	int64 Written = 0;
	for (const FString& Path : Paths)
	{
		// Entry paths come from a saved asset, so refuse any that would land outside the chosen folder.
		FString Target = FPaths::Combine(Root, Path);
		FPaths::NormalizeFilename(Target);
		if (!FPaths::CollapseRelativeDirectories(Target) || !FPaths::IsUnderDirectory(Target, Root))
		{
			OutError = FString::Printf(TEXT("Entry %s would be written outside %s."), *Path, *Root);
			return false;
		}
		TArray<uint8> Bytes;
		if (!Source->Read(Path, Bytes, OutError))
		{
			return false;
		}
		if (!FFileHelper::SaveArrayToFile(Bytes, *Target))
		{
			OutError = FString::Printf(TEXT("Cannot write %s."), *Target);
			return false;
		}
		Written += Bytes.Num();
	}
	UE_LOGF(LogTextureSynthesis, Display, "TS config asset %ls: exported %d files (%lld bytes) to %ls", *GetPathName(), Paths.Num(), Written, *Root);
	return true;
}

void UTextureSynthesisConfig::Clear()
{
	{
		UE::TUniqueLock Lock(PayloadLock);
		// Frees the payload without loading it from disk first.
		Payload.RemoveBulkData();
		Entries.Reset();
		ModelVersion.Reset();
		NumEntries = 0;
		RawSize = 0;
		StoredSize = 0;
		++ContentGeneration;
		CurrentSource.Reset();
	}
	SetModelInfo(FConstStructView());
	MarkPackageDirty();
	const int32 Dropped = UE::TextureSynthesis::ConfigPrivate::DropCachesOfOldContent();
	UE_LOGF(LogTextureSynthesis, Display, "TS config asset %ls: cleared; %d shared model(s) dropped", *GetPathName(), Dropped);
}
#endif

#undef LOCTEXT_NAMESPACE
