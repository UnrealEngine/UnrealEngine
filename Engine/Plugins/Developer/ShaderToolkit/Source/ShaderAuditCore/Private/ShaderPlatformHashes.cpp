// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderPlatformHashes.h"

#include "Async/ParallelFor.h"
#include "Containers/Map.h"
#include "HAL/FileManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/Compression.h"
#include "Misc/Guid.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ShaderAuditSession.h"
#include "ShaderBytecodeDatabase.h"
#include "ShaderCompileWorkerUtil.h"
#include "Templates/UniquePtr.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogShaderPlatformHashes, Log, All);

namespace UE::ShaderAudit
{
	// Bump when a GetPlatformShaderHash implementation changes its output, so old sidecar files are recomputed.
	static constexpr uint32 PlatformHashesFileVersion = 3;

	static const IShaderFormat* FindShaderFormat(FName Format)
	{
		if (ITargetPlatformManagerModule* TargetPlatformManager = FModuleManager::GetModulePtr<ITargetPlatformManagerModule>("TargetPlatform"))
		{
			// Editor: only the formats of the active target platforms.
			return TargetPlatformManager->FindShaderFormat(Format);
		}
		// Standalone viewer: no TargetPlatformManager; this loads every shader format module once.
		for (const IShaderFormat* Candidate : FShaderCompileWorkerUtil::GetShaderFormats())
		{
			TArray<FName> SupportedFormats;
			Candidate->GetSupportedFormats(SupportedFormats);
			if (SupportedFormats.Contains(Format))
			{
				return Candidate;
			}
		}
		return nullptr;
	}

	// Archive file names are ShaderArchive-<Library>-<Format>-<Platform>. NAME_None for other names.
	static FName GetArchiveShaderFormat(FStringView FilePath)
	{
		FStringView Name = FPathViews::GetBaseFilename(FilePath);
		const FStringView Prefix = TEXTVIEW("ShaderArchive-");
		if (!Name.StartsWith(Prefix))
		{
			return NAME_None;
		}
		Name.RightChopInline(Prefix.Len());
		int32 PlatformSeparator;
		if (!Name.FindLastChar(TEXT('-'), PlatformSeparator) || PlatformSeparator == Name.Len() - 1)
		{
			return NAME_None;
		}
		Name.LeftInline(PlatformSeparator);
		int32 FormatSeparator;
		if (!Name.FindLastChar(TEXT('-'), FormatSeparator) || FormatSeparator == 0 || FormatSeparator == Name.Len() - 1)
		{
			return NAME_None;
		}
		return FName(Name.RightChop(FormatSeparator + 1));
	}

	struct FArchiveFormat
	{
		FName Format;
		const IShaderFormat* ShaderFormat = nullptr;
	};

	// One entry per archive of the database, indexed like FShaderBytecodeInfo::ArchiveIndex: a database can mix formats (e.g. several RHIs of one platform).
	// Game thread: the first call loads the shader format modules.
	static TArray<FArchiveFormat> GetArchiveFormats(const FShaderBytecodeDatabase& Database)
	{
		TArray<FArchiveFormat> Formats;
		for (const FShaderArchiveSource& Archive : Database.GetArchives())
		{
			FArchiveFormat& ArchiveFormat = Formats.AddDefaulted_GetRef();
			ArchiveFormat.Format = GetArchiveShaderFormat(Archive.FilePath);
			ArchiveFormat.ShaderFormat = ArchiveFormat.Format.IsNone() ? nullptr : FindShaderFormat(ArchiveFormat.Format);
		}
		return Formats;
	}

	static bool HasShaderFormat(TConstArrayView<FArchiveFormat> Formats)
	{
		return Formats.ContainsByPredicate([](const FArchiveFormat& ArchiveFormat) { return ArchiveFormat.ShaderFormat != nullptr; });
	}

	// FShaderCodeReader, which hooks may use, asserts on a bad optional-data size in the last 4 bytes; skip such code instead.
	static bool HasValidOptionalDataSize(TConstArrayView<uint8> Code)
	{
		if (Code.Num() < int32(sizeof(int32)))
		{
			return true;
		}
		int32 OptionalDataSize = 0;
		FMemory::Memcpy(&OptionalDataSize, Code.GetData() + Code.Num() - sizeof(int32), sizeof(OptionalDataSize));
		return OptionalDataSize >= 0 && OptionalDataSize <= Code.Num();
	}

	// Splits a packed entry (two compiles under one OutputHash, see CombineCodeOutputs):
	// [int32 key][uint32 primary length][uint32 secondary length][primary code][secondary code]. Other code is returned as the primary part.
	static void SplitPackedCode(const IShaderFormat& ShaderFormat, TConstArrayView<uint8> Code, TConstArrayView<uint8>& OutPrimary, TConstArrayView<uint8>& OutSecondary)
	{
		OutPrimary = Code;
		OutSecondary = {};
		constexpr int32 HeaderSize = sizeof(int32) + 2 * sizeof(uint32);
		const int32 PackedShaderKey = ShaderFormat.GetPackedShaderKey();
		if (PackedShaderKey == 0 || Code.Num() < HeaderSize)
		{
			return;
		}
		int32 Key = 0;
		uint32 PrimaryLength = 0;
		uint32 SecondaryLength = 0;
		FMemory::Memcpy(&Key, Code.GetData(), sizeof(Key));
		FMemory::Memcpy(&PrimaryLength, Code.GetData() + sizeof(Key), sizeof(PrimaryLength));
		FMemory::Memcpy(&SecondaryLength, Code.GetData() + sizeof(Key) + sizeof(PrimaryLength), sizeof(SecondaryLength));
		if (Key != PackedShaderKey || uint64(HeaderSize) + PrimaryLength + SecondaryLength > uint64(Code.Num()))
		{
			return;
		}
		OutPrimary = Code.Slice(HeaderSize, PrimaryLength);
		OutSecondary = Code.Slice(HeaderSize + PrimaryLength, SecondaryLength);
	}

	static void GetSymbolNames(const IShaderFormat& ShaderFormat, FName Format, FShaderPlatformHash& Shader)
	{
		ShaderFormat.GetShaderSymbolNames(Format, Shader.PlatformHash, Shader.SymbolNames);
		if (!Shader.PlatformHashSecondary.IsEmpty())
		{
			TArray<FString> SecondaryNames;
			ShaderFormat.GetShaderSymbolNames(Format, Shader.PlatformHashSecondary, SecondaryNames);
			Shader.SymbolNames.Append(MoveTemp(SecondaryNames));
		}
	}

	// Identifies what a sidecar file was computed from: a rewritten library changes size or time, a new compiler changes the format version.
	static FString GetArchivesKey(const FShaderBytecodeDatabase& Database, TConstArrayView<FArchiveFormat> Formats)
	{
		FString Key;
		for (int32 ArchiveIndex = 0; ArchiveIndex < Formats.Num(); ++ArchiveIndex)
		{
			const FArchiveFormat& ArchiveFormat = Formats[ArchiveIndex];
			const FString& FilePath = Database.GetArchives()[ArchiveIndex].FilePath;
			const FFileStatData Stat = IFileManager::Get().GetStatData(*FilePath);
			const uint32 FormatVersion = ArchiveFormat.ShaderFormat ? ArchiveFormat.ShaderFormat->GetVersion(ArchiveFormat.Format) : 0;
			Key += FString::Printf(TEXT("%s;%lld;%lld;%u\n"), *FilePath, Stat.FileSize, Stat.ModificationTime.GetTicks(), FormatVersion);
		}
		return Key;
	}

	// Contents of a .platformhashes file: parallel arrays over every shader of the database, including shaders the SHK doesn't list.
	struct FPlatformHashesFile
	{
		TArray<FShaderHash> OutputHashes;
		TArray<TArray<uint8>> PlatformHashes;
		TArray<TArray<uint8>> SecondaryHashes;
	};

	static bool LoadPlatformHashesFile(const FString& Path, const FString& ArchivesKey, FPlatformHashesFile& Index)
	{
		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
		if (!Reader)
		{
			return false;
		}
		uint32 FileVersion = 0;
		FString FileArchivesKey;
		*Reader << FileVersion;
		if (Reader->IsError() || FileVersion != PlatformHashesFileVersion)
		{
			return false;
		}
		*Reader << FileArchivesKey;
		if (Reader->IsError() || FileArchivesKey != ArchivesKey)
		{
			return false;
		}
		*Reader << Index.OutputHashes << Index.PlatformHashes << Index.SecondaryHashes;
		return !Reader->IsError() && Index.OutputHashes.Num() == Index.PlatformHashes.Num() && Index.OutputHashes.Num() == Index.SecondaryHashes.Num();
	}

	static void SavePlatformHashesFile(const FString& Path, FString ArchivesKey, FPlatformHashesFile& Index)
	{
		// The arrays are parallel; LoadPlatformHashesFile rejects a file where they differ.
		check(Index.OutputHashes.Num() == Index.PlatformHashes.Num() && Index.OutputHashes.Num() == Index.SecondaryHashes.Num());
		// Write to a temp file and move it, so a crash or a second viewer never leaves a partial file.
		const FString TempPath = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".sav-download");
		bool bSaved = false;
		if (TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*TempPath)); Writer)
		{
			uint32 FileVersion = PlatformHashesFileVersion;
			*Writer << FileVersion << ArchivesKey << Index.OutputHashes << Index.PlatformHashes << Index.SecondaryHashes;
			bSaved = Writer->Close();
		}
		if (!bSaved || !IFileManager::Get().Move(*Path, *TempPath, true, true, false, true))
		{
			IFileManager::Get().Delete(*TempPath, false, false, true);
			UE_LOGF(LogShaderPlatformHashes, Warning, "Cannot write %ls; platform hashes are recomputed on every session open", *Path);
		}
	}

	bool ComputePlatformShaderHashes(
		const FShaderBytecodeDatabase& Database,
		TConstArrayView<FShaderHash> Hashes,
		TArray<FShaderPlatformHash>& Out)
	{
		Out.Reset();
		const TArray<FArchiveFormat> Formats = GetArchiveFormats(Database);
		if (!HasShaderFormat(Formats))
		{
			return false;
		}
		constexpr int32 BatchSize = 16384;
		std::atomic<bool> bAllRead = true;
		for (int32 Start = 0; Start < Hashes.Num(); Start += BatchSize)
		{
			const TConstArrayView<FShaderHash> Batch = Hashes.Slice(Start, FMath::Min(BatchSize, Hashes.Num() - Start));
			TMap<FShaderHash, FSharedBuffer> Blobs;
			Database.ReadCompressedBlobs(Batch, Blobs);
			const TMap<FShaderHash, FSharedBuffer>& ConstBlobs = Blobs;
			TArray<FShaderPlatformHash> Results;
			Results.SetNum(Batch.Num());
			ParallelFor(Batch.Num(), [&Database, Batch, &ConstBlobs, &Results, &bAllRead, &Formats](int32 Index)
			{
				const FShaderBytecodeInfo* Info = Database.Find(Batch[Index]);
				if (!Info || !Formats[Info->ArchiveIndex].ShaderFormat)
				{
					return;
				}
				const IShaderFormat& ShaderFormat = *Formats[Info->ArchiveIndex].ShaderFormat;
				const FName Format = Formats[Info->ArchiveIndex].Format;
				const FSharedBuffer* Blob = ConstBlobs.Find(Batch[Index]);
				if (!Blob || Blob->GetSize() != Info->CompressedSize || Info->UncompressedSize > MAX_int32)
				{
					bAllRead = false;
					return;
				}
				TArray<uint8> Decompressed;
				TConstArrayView<uint8> Code(static_cast<const uint8*>(Blob->GetData()), Info->CompressedSize);
				if (Info->CompressedSize != Info->UncompressedSize)
				{
					Decompressed.SetNumUninitialized(Info->UncompressedSize);
					if (!FCompression::UncompressMemory(NAME_Oodle, Decompressed.GetData(), Decompressed.Num(), Blob->GetData(), Blob->GetSize()))
					{
						bAllRead = false;
						return;
					}
					Code = Decompressed;
				}
				TConstArrayView<uint8> Primary;
				TConstArrayView<uint8> Secondary;
				SplitPackedCode(ShaderFormat, Code, Primary, Secondary);
				FShaderPlatformHash& Result = Results[Index];
				if (!HasValidOptionalDataSize(Primary) || !ShaderFormat.GetPlatformShaderHash(Format, Primary, Result.PlatformHash))
				{
					Result.PlatformHash.Reset();
					return;
				}
				if (!Secondary.IsEmpty() && (!HasValidOptionalDataSize(Secondary) || !ShaderFormat.GetPlatformShaderHash(Format, Secondary, Result.PlatformHashSecondary)))
				{
					Result.PlatformHashSecondary.Reset();
				}
				Result.OutputHash = Batch[Index];
				GetSymbolNames(ShaderFormat, Format, Result);
			});
			for (FShaderPlatformHash& Result : Results)
			{
				if (!Result.PlatformHash.IsEmpty())
				{
					Out.Add(MoveTemp(Result));
				}
			}
		}
		return bAllRead;
	}

	static void AddBytecodeDatabaseShaders(FShaderAuditSession& Session, const FShaderBytecodeDatabase& Database)
	{
		for (const FShaderHash& Hash : Database.GetHashes())
		{
			const FShaderBytecodeInfo& Info = *Database.Find(Hash);
			int32& UniqueShaderId = Session.ShaderHashToIndex.FindOrAdd(Hash, INDEX_NONE);
			if (UniqueShaderId == INDEX_NONE)
			{
				UniqueShaderId = Session.UniqueShaders.Num();
				Session.UniqueShaders.AddDefaulted_GetRef().OutputHash = Hash;
			}
			FShaderAuditSession::FUniqueShader& UniqueShader = Session.UniqueShaders[UniqueShaderId];
			UniqueShader.CompressedSize = Info.CompressedSize;
			UniqueShader.UncompressedSize = Info.UncompressedSize;
			UniqueShader.ArchiveCount = Info.ArchiveCount;
		}
	}

	bool LoadOrComputePlatformHashes(FShaderAuditSession& Session)
	{
		FPlatformHashesFile File;
		// Progress can pump Slate; publish row/hash changes only when preparation is complete.
		ON_SCOPE_EXIT
		{
			if (Session.BytecodeDatabase)
			{
				AddBytecodeDatabaseShaders(Session, *Session.BytecodeDatabase);
			}
			for (FShaderAuditSession::FUniqueShader& UniqueShader : Session.UniqueShaders)
			{
				UniqueShader.PlatformHash.Reset();
				UniqueShader.PlatformHashSecondary.Reset();
			}
			for (int32 Index = 0; Index < File.OutputHashes.Num(); ++Index)
			{
				if (const int32* UniqueShaderId = Session.ShaderHashToIndex.Find(File.OutputHashes[Index]))
				{
					Session.UniqueShaders[*UniqueShaderId].PlatformHash = MoveTemp(File.PlatformHashes[Index]);
					Session.UniqueShaders[*UniqueShaderId].PlatformHashSecondary = MoveTemp(File.SecondaryHashes[Index]);
				}
			}
			Session.OnBytecodeChanged.Broadcast();
		};
		if (!Session.BytecodeDatabase)
		{
			return false;
		}
		const FShaderBytecodeDatabase& Database = *Session.BytecodeDatabase;
		const TArray<FArchiveFormat> Formats = GetArchiveFormats(Database);
		if (!HasShaderFormat(Formats))
		{
			return false;
		}

		const FString FilePath = FPaths::GetBaseFilename(Database.GetArchives()[0].FilePath, false) + TEXT(".platformhashes");
		const FString ArchivesKey = GetArchivesKey(Database, Formats);
		if (!LoadPlatformHashesFile(FilePath, ArchivesKey, File))
		{
			File = {};
			TArray<FShaderPlatformHash> All;
			const bool bAllRead = ComputePlatformShaderHashes(Database, Database.GetHashes(), All);
			for (FShaderPlatformHash& Shader : All)
			{
				File.OutputHashes.Add(Shader.OutputHash);
				File.PlatformHashes.Add(MoveTemp(Shader.PlatformHash));
				File.SecondaryHashes.Add(MoveTemp(Shader.PlatformHashSecondary));
			}
			// A partial file would hide the unread shaders until the archives change; recompute next time instead.
			if (bAllRead)
			{
				SavePlatformHashesFile(FilePath, ArchivesKey, File);
			}
		}
		return true;
	}

	void FindShadersByPlatformHash(
		const FShaderAuditSession& Session,
		TConstArrayView<TArray<uint8>> PlatformHashes,
		TArray<FShaderPlatformHash>& Out)
	{
		Out.Reset();
		if (!Session.BytecodeDatabase)
		{
			return;
		}
		const FShaderBytecodeDatabase& Database = *Session.BytecodeDatabase;
		const TArray<FArchiveFormat> Formats = GetArchiveFormats(Database);
		const TSet<TArray<uint8>> WantedHashes(PlatformHashes);
		for (int32 UniqueShaderId = 0; UniqueShaderId < Session.UniqueShaders.Num(); ++UniqueShaderId)
		{
			const FShaderAuditSession::FUniqueShader& UniqueShader = Session.UniqueShaders[UniqueShaderId];
			// Parsed hashes are never empty, so an empty hash matches nothing.
			if (WantedHashes.Contains(UniqueShader.PlatformHash) || WantedHashes.Contains(UniqueShader.PlatformHashSecondary))
			{
				FShaderPlatformHash& Match = Out.AddDefaulted_GetRef();
				Match.OutputHash = UniqueShader.OutputHash;
				Match.PlatformHash = UniqueShader.PlatformHash;
				Match.PlatformHashSecondary = UniqueShader.PlatformHashSecondary;
				if (const FShaderBytecodeInfo* Info = Database.Find(Match.OutputHash); Info && Formats[Info->ArchiveIndex].ShaderFormat)
				{
					GetSymbolNames(*Formats[Info->ArchiveIndex].ShaderFormat, Formats[Info->ArchiveIndex].Format, Match);
				}
			}
		}
	}
}
