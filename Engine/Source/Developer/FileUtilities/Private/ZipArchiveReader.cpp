// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FileUtilities/ZipArchiveReader.h"

#if WITH_EDITOR

#include "Containers/StringConv.h"
#include "Containers/Map.h"
#include "FileUtilities/ZipFileMetaData.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "libzip/zip.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Misc/Crc.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeExit.h"
#include "ZipArchivePrivate.h"

#include <cerrno>

class FZipArchiveReader::FImpl
{
private:
	TMap<FString, zip_int64_t> EmbeddedFileToIndex;
	TArray<UE::FileUtilities::FZipArchiveEntry> Entries;
	UE::FileUtilities::FZipArchiveReaderOptions Options;
	// The last error from ZipSourceFunctionReader; libzip asks for it with ZIP_SOURCE_ERROR after a command fails.
	zip_error_t SourceError;
	IFileHandle* FileHandle = nullptr;
	zip_source_t* ZipFileSource = nullptr;
	zip_t* ZipFile = nullptr;
	uint64 FilePos = 0;
	uint64 FileSize = 0;

	void Open(FOutputDevice* ErrorHandler);
	void Destruct();
	zip_int64_t ZipSourceFunctionReader(void* OutData, zip_uint64_t DataLen, zip_source_cmd_t Command);

	static zip_int64_t ZipSourceFunctionReaderStatic(void* InUserData, void* OutData, zip_uint64_t DataLen,
		zip_source_cmd_t Command);

public:
	FImpl(IFileHandle* InFileHandle, const UE::FileUtilities::FZipArchiveReaderOptions& InOptions, FOutputDevice* ErrorHandler);
	~FImpl();

	bool IsValid() const;
	TArray<FString> GetFileNames() const;
	TArray<UE::FileUtilities::FZipArchiveEntry> GetEntries() const
	{
		return Entries;
	}
	bool TryReadFile(FStringView FileName, TArray<uint8>& OutData, FOutputDevice* ErrorHandler, UE::FileUtilities::FZipFileMetaData* OutMetadata) const;
};


FZipArchiveReader::FZipArchiveReader(IFileHandle* InFileHandle, FOutputDevice* ErrorHandler)
	: FZipArchiveReader(InFileHandle, UE::FileUtilities::FZipArchiveReaderOptions(), ErrorHandler)
{
}

FZipArchiveReader::FZipArchiveReader(IFileHandle* InFileHandle, const UE::FileUtilities::FZipArchiveReaderOptions& Options,
	FOutputDevice* ErrorHandler)
	: Impl(MakeUnique<FZipArchiveReader::FImpl>(InFileHandle, Options, ErrorHandler))
{
}

TArray<UE::FileUtilities::FZipArchiveEntry> FZipArchiveReader::GetEntries() const
{
	return Impl->GetEntries();
}

// Defined in CPP so that TUniquePtr destructor has access to FImpl definition.
FZipArchiveReader::~FZipArchiveReader() = default;

bool FZipArchiveReader::IsValid() const
{
	return Impl->IsValid();
}

TArray<FString> FZipArchiveReader::GetFileNames() const
{
	return Impl->GetFileNames();
}

bool FZipArchiveReader::TryReadFile(
	FStringView FileName, TArray<uint8>& OutData, FOutputDevice* ErrorHandler, UE::FileUtilities::FZipFileMetaData* OutMetadata
	) const
{
	return Impl->TryReadFile(FileName, OutData, ErrorHandler, OutMetadata);
}

FZipArchiveReader::FImpl::FImpl(IFileHandle* InFileHandle, const UE::FileUtilities::FZipArchiveReaderOptions& InOptions,
	FOutputDevice* ErrorHandler)
	: Options(InOptions)
	, FileHandle(InFileHandle)
{
	zip_error_init(&SourceError);
	Open(ErrorHandler);
}

void FZipArchiveReader::FImpl::Open(FOutputDevice* ErrorHandler)
{
	auto Fail = [this, ErrorHandler](const FString& Message)
	{
		if (ErrorHandler)
		{
			ErrorHandler->Log(LogZipArchive.GetCategoryName(), ELogVerbosity::Display, Message);
		}
		Destruct();
	};
	if (!FileHandle)
	{
		return Fail(TEXT("No zip file handle."));
	}
	const int64 Size = FileHandle->Size();
	if (Size < 0)
	{
		return Fail(TEXT("Could not get the size of the zip file."));
	}
	if (static_cast<uint64>(Size) > Options.MaxArchiveSize)
	{
		return Fail(FString::Printf(TEXT("Zip file size %" INT64_FMT " exceeds the limit of %" UINT64_FMT "."), Size, Options.MaxArchiveSize));
	}
	if (Options.MaxEntries < 0)
	{
		return Fail(TEXT("MaxEntries must not be negative."));
	}
	if (!FileHandle->Seek(0))
	{
		return Fail(TEXT("Could not seek to the start of the zip file."));
	}
	FileSize = static_cast<uint64>(Size);

	zip_error_t ZipError;
	zip_error_init(&ZipError);
	ON_SCOPE_EXIT
	{
		zip_error_fini(&ZipError);
	};
	ZipFileSource = zip_source_function_create(ZipSourceFunctionReaderStatic, this, &ZipError);
	if (!ZipFileSource)
	{
		return Fail(FString::Printf(TEXT("Could not create ZipSourceFunction: %hs"), zip_error_strerror(&ZipError)));
	}
	const int32 OpenFlags = ZIP_RDONLY | (Options.bValidateEntries ? ZIP_CHECKCONS : 0);
	ZipFile = zip_open_from_source(ZipFileSource, OpenFlags, &ZipError);
	if (!ZipFile)
	{
		return Fail(FString::Printf(TEXT("Could not parse zip file: %hs"), zip_error_strerror(&ZipError)));
	}
	// zip_open_from_source transfers ownership only on success. Do not touch the source after discarding the archive.
	ZipFileSource = nullptr;

	const zip_int64_t NumberOfFiles = zip_get_num_entries(ZipFile, 0);
	if (NumberOfFiles < 0 || NumberOfFiles > Options.MaxEntries)
	{
		return Fail(FString::Printf(TEXT("Invalid number of embedded files in the zip: %" INT64_FMT " (limit %d)."),
			static_cast<int64>(NumberOfFiles), Options.MaxEntries));
	}
	EmbeddedFileToIndex.Reserve(static_cast<int32>(NumberOfFiles));
	Entries.Reserve(static_cast<int32>(NumberOfFiles));
	uint64 TotalSize = 0;
	for (zip_int64_t Index = 0; Index < NumberOfFiles; ++Index)
	{
		zip_stat_t Stat;
		zip_stat_init(&Stat);
		if (zip_stat_index(ZipFile, Index, 0 /* flags */, &Stat) != 0)
		{
			return Fail(FString::Printf(TEXT("Could not get stat for embedded file %" INT64_FMT "."), static_cast<int64>(Index)));
		}
		if (!(Stat.valid & ZIP_STAT_NAME) || !Stat.name)
		{
			return Fail(FString::Printf(TEXT("Stat for embedded file %" INT64_FMT " does not include name."), static_cast<int64>(Index)));
		}
		// libzip returns UTF-8 after applying the ZIP flag/CP437 policy, independent of the format used by the archive internally.
		FString Name(UTF8_TO_TCHAR(Stat.name));
		if (Options.bValidateEntries)
		{
			TArray<FString> Missing;
			if (!(Stat.valid & ZIP_STAT_SIZE))
			{
				Missing.Add(TEXT("size"));
			}
			if (!(Stat.valid & ZIP_STAT_COMP_SIZE))
			{
				Missing.Add(TEXT("compressed size"));
			}
			if (!(Stat.valid & ZIP_STAT_CRC))
			{
				Missing.Add(TEXT("CRC"));
			}
			if (!Missing.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("Stat for embedded file %s does not include %s."), *Name, *FString::Join(Missing, TEXT(", "))));
			}
			const auto RoundTrip = StringCast<UTF8CHAR>(*Name);
			// libzip 1.9.2 checks UTF-8 continuation bytes, but not overlong encodings or invalid scalar values.
			if (RoundTrip.Length() != FCStringAnsi::Strlen(Stat.name)
				|| FMemory::Memcmp(RoundTrip.Get(), Stat.name, RoundTrip.Length()) != 0)
			{
				return Fail(FString::Printf(TEXT("Embedded file name %s is not valid UTF-8."), *Name));
			}
			if (Name.IsEmpty() || EmbeddedFileToIndex.Contains(Name))
			{
				return Fail(FString::Printf(TEXT("Embedded file %" INT64_FMT " has an empty or duplicate name: %s"), static_cast<int64>(Index), *Name));
			}
		}
		if (Stat.valid & ZIP_STAT_SIZE)
		{
			if (Stat.size > Options.MaxEntrySize || Stat.size > Options.MaxTotalUncompressedSize - TotalSize)
			{
				return Fail(FString::Printf(TEXT("Embedded file %s has size %" UINT64_FMT ", which exceeds the entry or total size limit."),
					*Name, static_cast<uint64>(Stat.size)));
			}
			TotalSize += Stat.size;
		}
		EmbeddedFileToIndex.Add(Name, Index);
		Entries.Add({ MoveTemp(Name), Stat.size, Stat.comp_size });
	}
}

FZipArchiveReader::FImpl::~FImpl()
{
	Destruct();
	zip_error_fini(&SourceError);
}

void FZipArchiveReader::FImpl::Destruct()
{
	EmbeddedFileToIndex.Empty();
	Entries.Empty();
	if (ZipFile)
	{
		zip_discard(ZipFile);
		ZipFile = nullptr;
	}
	if (ZipFileSource)
	{
		zip_source_free(ZipFileSource);
		ZipFileSource = nullptr;
	}
	delete FileHandle;
	FileHandle = nullptr;
}

bool FZipArchiveReader::FImpl::IsValid() const
{
	return ZipFile != nullptr;
}

TArray<FString> FZipArchiveReader::FImpl::GetFileNames() const
{
	TArray<FString> Result;
	EmbeddedFileToIndex.GenerateKeyArray(Result);
	return Result;
}

bool FZipArchiveReader::FImpl::TryReadFile(
	FStringView FileName, TArray<uint8>& OutData, FOutputDevice* ErrorHandler, UE::FileUtilities::FZipFileMetaData* OutMetadata
	) const
{
	OutData.Reset();
	if (OutMetadata)
	{
		*OutMetadata = {};
	}
	auto Fail = [&OutData, ErrorHandler](const FString& Message)
	{
		OutData.Reset();
		if (ErrorHandler)
		{
			ErrorHandler->Log(LogZipArchive.GetCategoryName(), ELogVerbosity::Display, Message);
		}
		return false;
	};
	if (!ZipFile)
	{
		return Fail(TEXT("The zip file is not valid."));
	}
	const zip_int64_t* Index = EmbeddedFileToIndex.FindByHash(GetTypeHash(FileName), FileName);
	if (!Index)
	{
		return Fail(FString::Printf(TEXT("File %.*s was not found in the zip file's list of embedded files."),
			FileName.Len(), FileName.GetData()));
	}
	zip_stat_t Stat;
	zip_stat_init(&Stat);
	if (zip_stat_index(ZipFile, *Index, 0 /* flags */, &Stat) != 0)
	{
		return Fail(FString::Printf(TEXT("Could not get stat for embedded file %.*s."), FileName.Len(), FileName.GetData()));
	}
	const bool bSizeKnown = (Stat.valid & ZIP_STAT_SIZE) != 0;
	if (Options.bValidateEntries && (!bSizeKnown || !(Stat.valid & ZIP_STAT_CRC)))
	{
		return Fail(FString::Printf(TEXT("Stat for embedded file %.*s does not include its size and CRC."), FileName.Len(), FileName.GetData()));
	}
	if ((Stat.valid & ZIP_STAT_ENCRYPTION_METHOD) && Stat.encryption_method != ZIP_EM_NONE)
	{
		return Fail(FString::Printf(TEXT("Embedded file %.*s is encrypted, which is not supported."), FileName.Len(), FileName.GetData()));
	}
	if ((Stat.valid & ZIP_STAT_COMP_METHOD) && !zip_compression_method_supported(Stat.comp_method, 0))
	{
		return Fail(FString::Printf(TEXT("Embedded file %.*s uses compression method %d, which is not supported."),
			FileName.Len(), FileName.GetData(), static_cast<int32>(Stat.comp_method)));
	}
	const uint64 SizeLimit = FMath::Min<uint64>(Options.MaxEntrySize, MAX_int32);
	if (bSizeKnown && Stat.size > SizeLimit)
	{
		return Fail(FString::Printf(TEXT("Embedded file %.*s has size %" UINT64_FMT ", which exceeds the read limit or TArray capacity."),
			FileName.Len(), FileName.GetData(), static_cast<uint64>(Stat.size)));
	}
	// Public libzip stats do not expose the entry's data offset. Bound the allocation hint by the whole archive,
	// not the source cursor used by libzip's seeks.
	const bool bCompressedSizeKnown = (Stat.valid & ZIP_STAT_COMP_SIZE) != 0;
	if (bCompressedSizeKnown && Stat.comp_size > FileSize)
	{
		return Fail(FString::Printf(TEXT("Embedded file %.*s declares a compressed size larger than the zip file."),
			FileName.Len(), FileName.GetData()));
	}
	zip_file_t* EmbeddedFile = zip_fopen_index(ZipFile, *Index, 0 /* flags */);
	if (!EmbeddedFile)
	{
		return Fail(FString::Printf(TEXT("zip_fopen_index failed for %.*s: %hs"), FileName.Len(), FileName.GetData(),
			zip_error_strerror(zip_get_error(ZipFile))));
	}

	// The output grows from the compressed size rather than trusting the declared size, so a small entry cannot
	// demand a large allocation. Clamp before doubling to keep the arithmetic bounded by the TArray size limit.
	const uint64 OutputLimit = bSizeKnown ? static_cast<uint64>(Stat.size) : SizeLimit;
	constexpr uint64 UnknownCompressedSizeHint = 64 * 1024;
	const uint64 InputSizeHint = FMath::Min<uint64>(bCompressedSizeKnown ? static_cast<uint64>(Stat.comp_size) : UnknownCompressedSizeHint, OutputLimit);
	uint64 BufferSize = FMath::Min<uint64>(OutputLimit, FMath::Max<uint64>(1, InputSizeHint * 2));
	OutData.Reserve(static_cast<int32>(BufferSize));
	OutData.SetNumUninitialized(static_cast<int32>(BufferSize), EAllowShrinking::No);
	uint64 TotalRead = 0;
	uint32 Crc = 0;
	FString ReadError;
	while (TotalRead < OutputLimit)
	{
		if (TotalRead == BufferSize)
		{
			BufferSize = FMath::Min<uint64>(OutputLimit, BufferSize * 2);
			OutData.Reserve(static_cast<int32>(BufferSize));
			OutData.SetNumUninitialized(static_cast<int32>(BufferSize), EAllowShrinking::No);
		}
		const zip_uint64_t Requested = BufferSize - TotalRead;
		uint8* Destination = OutData.GetData() + static_cast<int32>(TotalRead);
		const zip_int64_t Read = zip_fread(EmbeddedFile, Destination, Requested);
		if (Read < 0)
		{
			ReadError = UTF8_TO_TCHAR(zip_file_strerror(EmbeddedFile));
			break;
		}
		if (Read == 0)
		{
			if (bSizeKnown)
			{
				ReadError = TEXT("the data is smaller than its declared size");
			}
			break;
		}
		if (static_cast<zip_uint64_t>(Read) > Requested)
		{
			ReadError = TEXT("zip_fread returned more data than requested");
			break;
		}
		Crc = FCrc::MemCrc32(Destination, static_cast<int32>(Read), Crc);
		TotalRead += static_cast<uint64>(Read);
	}
	// libzip validates CRC and length only when a read reaches the end of the entry, so validation reads one byte past
	// the declared size. With an unknown size, stopping at the limit must not silently truncate a larger entry.
	if (ReadError.IsEmpty() && (Options.bValidateEntries || (!bSizeKnown && TotalRead == OutputLimit)))
	{
		uint8 ExtraByte;
		const zip_int64_t ExtraRead = zip_fread(EmbeddedFile, &ExtraByte, 1);
		if (ExtraRead < 0)
		{
			ReadError = UTF8_TO_TCHAR(zip_file_strerror(EmbeddedFile));
		}
		else if (ExtraRead > 0)
		{
			ReadError = bSizeKnown ? TEXT("the data is larger than its declared size") : TEXT("the data exceeds the read limit");
		}
	}
	const int32 CloseResult = zip_fclose(EmbeddedFile);
	if (!ReadError.IsEmpty())
	{
		return Fail(FString::Printf(TEXT("Could not read embedded file %.*s: %s"), FileName.Len(), FileName.GetData(), *ReadError));
	}
	// libzip 1.9.2 bypasses its CRC layer for zero compressed bytes, so check CRC ourselves as well.
	if (Options.bValidateEntries && (CloseResult != 0 || Crc != Stat.crc))
	{
		return Fail(FString::Printf(TEXT("Embedded file %.*s does not match its declared CRC."), FileName.Len(), FileName.GetData()));
	}
	OutData.SetNum(static_cast<int32>(TotalRead), EAllowShrinking::No);
	if (OutMetadata && (Stat.valid & ZIP_STAT_MTIME))
	{
		OutMetadata->Timestamp = FDateTime::FromUnixTimestamp(Stat.mtime);
	}
	return true;
}

zip_int64_t FZipArchiveReader::FImpl::ZipSourceFunctionReaderStatic(
	void* InUserData, void* OutData, zip_uint64_t DataLen, zip_source_cmd_t Command)
{
	return reinterpret_cast<FZipArchiveReader::FImpl*>(InUserData)->ZipSourceFunctionReader(
		OutData, DataLen, Command);
}

zip_int64_t FZipArchiveReader::FImpl::ZipSourceFunctionReader(
	void* OutData, zip_uint64_t DataLen, zip_source_cmd_t Command)
{
	switch (Command)
	{
	case ZIP_SOURCE_OPEN:
		zip_error_set(&SourceError, ZIP_ER_OK, 0);
		if (!FileHandle->Seek(0))
		{
			zip_error_set(&SourceError, ZIP_ER_SEEK, EIO);
			return -1;
		}
		FilePos = 0;
		return 0;
	case ZIP_SOURCE_READ:
		if (FilePos == FileSize)
		{
			return 0;
		}
		DataLen = FMath::Min(static_cast<zip_uint64_t>(FileSize - FilePos), DataLen);
		if (DataLen == 0)
		{
			return 0;
		}
		if (!FileHandle->Read(reinterpret_cast<uint8*>(OutData), static_cast<int64>(DataLen))
			|| FileHandle->Tell() != static_cast<int64>(FilePos + DataLen))
		{
			zip_error_set(&SourceError, ZIP_ER_READ, EIO);
			return -1;
		}
		FilePos += DataLen;
		return DataLen;
	case ZIP_SOURCE_CLOSE:
		return 0;
	case ZIP_SOURCE_STAT:
	{
		if (DataLen < sizeof(zip_stat_t))
		{
			zip_error_set(&SourceError, ZIP_ER_INVAL, 0);
			return -1;
		}
		zip_stat_t* OutStat = reinterpret_cast<zip_stat_t*>(OutData);
		zip_stat_init(OutStat);
		OutStat->size = FileSize;
		OutStat->comp_size = FileSize;
		OutStat->comp_method = ZIP_CM_STORE;
		OutStat->encryption_method = ZIP_EM_NONE;
		OutStat->valid = ZIP_STAT_SIZE | ZIP_STAT_COMP_SIZE | ZIP_STAT_COMP_METHOD | ZIP_STAT_ENCRYPTION_METHOD;
		return sizeof(*OutStat);
	}
	case ZIP_SOURCE_ERROR:
		return zip_error_to_data(&SourceError, OutData, DataLen);
	case ZIP_SOURCE_FREE:
		return 0;
	case ZIP_SOURCE_SEEK:
	{
		zip_int64_t NewOffset = zip_source_seek_compute_offset(FilePos, FileSize, OutData, DataLen, &SourceError);
		if (NewOffset < 0 || FileSize < static_cast<uint64>(NewOffset))
		{
			return -1;
		}

		if (!FileHandle->Seek(NewOffset))
		{
			zip_error_set(&SourceError, ZIP_ER_SEEK, EIO);
			return -1;
		}
		FilePos = NewOffset;
		return 0;
	}
	case ZIP_SOURCE_TELL:
		return static_cast<zip_int64_t>(FilePos);
	case ZIP_SOURCE_SUPPORTS:
		return zip_source_make_command_bitmap(ZIP_SOURCE_OPEN, ZIP_SOURCE_READ, ZIP_SOURCE_CLOSE, ZIP_SOURCE_STAT,
			ZIP_SOURCE_ERROR, ZIP_SOURCE_FREE, ZIP_SOURCE_SEEK, ZIP_SOURCE_TELL, ZIP_SOURCE_SUPPORTS, -1);
	default:
		zip_error_set(&SourceError, ZIP_ER_OPNOTSUPP, 0);
		return -1;
	}
}

#endif
