// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "FileUtilities/ZipArchiveWriter.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "HAL/PlatformFileManager.h"
#include "Logging/LogMacros.h"
#include "FileUtilities/ZipFileMetaData.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/Crc.h"
#include "Misc/Compression.h"
#include "Misc/Guid.h"


DEFINE_LOG_CATEGORY_STATIC(LogAutomationZipArchive, Log, All);

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_ENGINE

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZipArchiveTest, "FileUtilities.ZipArchive", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FZipArchiveTest::RunTest(const FString& InParameter)
{	
	const FString TempDir = FPaths::Combine(FPaths::AutomationTransientDir(), FGuid::NewGuid().ToString());
	const FString Prefix = TEXT("ZipArchiveTest");
	const FString TxtExtension = TEXT(".txt");
	const FString TempFileToZip = FPaths::CreateTempFilename(*TempDir, *Prefix, *TxtExtension);

	// Contents to be zipped
	const FString FileContents = TEXT("FileUtilities ZipArchive Test");

	const FString ZipExtension = TEXT(".zip");
	const FString ZipFilePath = FPaths::ConvertRelativePathToFull(FPaths::CreateTempFilename(*TempDir, *Prefix, *ZipExtension));
	const FString TestDirectory = FPaths::GetPath(ZipFilePath);

	// Make sure the directory where OpenWrite is called exists
	const bool bMakeTree = true;
	UTEST_TRUE("Making directory tree", IFileManager::Get().MakeDirectory(*TestDirectory, bMakeTree));

	ON_SCOPE_EXIT
	{
		// Make sure the Tmp folder gets deleted when the tests finishes
		const bool bRequireExists = true;
		const bool bRemoveTree = true;
		IFileManager::Get().DeleteDirectory(*TestDirectory, bRequireExists, bRemoveTree);
	};

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	
	{
		// Creates a zip file

		IFileHandle* ZipFile = PlatformFile.OpenWrite(*ZipFilePath);
		UTEST_NOT_NULL("Zip File is valid", ZipFile);

		FZipArchiveWriter ZipWriter{ ZipFile };

		auto ANSIFileContents = StringCast<ANSICHAR>(*FileContents);
		TConstArrayView<uint8> StringView((uint8*) ANSIFileContents.Get(), ANSIFileContents.Length());
		ZipWriter.AddFile(FPaths::GetCleanFilename(TempFileToZip), StringView, FDateTime::Now());

	}

#if WITH_EDITOR

	// FZipArchiveReader is editor only

	{
		// Reads the zip file and see if the contents are correct

		IFileHandle* ZipFile = PlatformFile.OpenRead(*ZipFilePath);
		UTEST_NOT_NULL("Zip File is valid", ZipFile);

		FZipArchiveReader ZipReader{ ZipFile };
		const TArray<FString> FileNames = ZipReader.GetFileNames();
		UTEST_EQUAL("File Count", FileNames.Num(), 1);

		for (const FString& FileName : FileNames)
		{
			TArray<uint8> FileContentsBuffer;
			UTEST_TRUE("Try Read File From Zip", ZipReader.TryReadFile(FileName, FileContentsBuffer));

			TConstArrayView<ANSICHAR> StringView((ANSICHAR*) FileContentsBuffer.GetData(), FileContentsBuffer.Num());
			UTEST_EQUAL("Are Contents the Same", FString{ StringView }, FileContents);
		}
	}

#endif // WITH_EDITOR
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZipArchiveCompressTest, "FileUtilities.ZipArchiveCompress", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FZipArchiveCompressTest::RunTest(const FString& InParameter)
{
	IFileManager& FileManager = IFileManager::Get();
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	FString FileExt = TEXT("");
	FString FileDir = TEXT("");
	bool bCompress = false;
	FString CmdLine = FCommandLine::Get();
	FParse::Value(*CmdLine, TEXT("zipArchiveExt="), FileExt, false);
	FParse::Value(*CmdLine, TEXT("zipArchiveDir="), FileDir, false);
	bCompress = FParse::Param(FCommandLine::Get(), TEXT("zipArchiveCompress"));

	// Didn't find any command line arguments, exit the test.
	if (FileExt.IsEmpty() || FileDir.IsEmpty())
	{
		return true;
	}

	const FString TestDirectory = FPaths::Combine(FPaths::AutomationTransientDir(), FGuid::NewGuid().ToString());
	PlatformFile.CreateDirectory(*TestDirectory);

	const FString ZipFilePath = FPaths::ConvertRelativePathToFull(FPaths::CreateTempFilename(*TestDirectory, TEXT("ZipArchiveCompressTest"), TEXT(".zip")));

	// Make sure the directory where OpenWrite is called exists
	const bool bMakeTree = true;
	UTEST_TRUE("Making directory tree", IFileManager::Get().MakeDirectory(*TestDirectory, bMakeTree));

	ON_SCOPE_EXIT
	{
		// Make sure the Tmp folder gets deleted when the tests finishes
		const bool bRequireExists = true;
		const bool bRemoveTree = true;
		FileManager.DeleteDirectory(*TestDirectory, bRequireExists, bRemoveTree);
	};

	// create the compress zip file
	{
		// Find all the files in the directory
		TArray<FString> FileToCompress;
		PlatformFile.FindFiles(FileToCompress, *FileDir, *FileExt);

		// Creates a zip file
		IFileHandle* ZipFile = PlatformFile.OpenWrite(*ZipFilePath);
		UTEST_NOT_NULL("Zip File is valid", ZipFile);

		EZipArchiveOptions ZipOptions = EZipArchiveOptions::RemoveDuplicate;
		if (bCompress)
		{
			ZipOptions |= EZipArchiveOptions::Deflate;
		}

		FZipArchiveWriter ZipWriter(ZipFile, ZipOptions);

		for (int Index = 0; Index < FileToCompress.Num(); Index++)
		{
			TUniquePtr<FArchive> Reader = TUniquePtr<FArchive>(FileManager.CreateFileReader(*FileToCompress[Index]));
			UTEST_TRUE("Fail to create the File archive reader", Reader.IsValid());

			int64 Size = Reader->TotalSize();
			TArray<uint8> RawData;
			RawData.AddUninitialized(Size);
			Reader->Serialize(RawData.GetData(), Size);
			Reader->Close();
			ZipWriter.AddFile(FileToCompress[Index], RawData, FDateTime::Now());
		}
	}

	UTEST_TRUE("Zip archive was written", FileManager.FileSize(*ZipFilePath) > 0);

#if WITH_EDITOR

	// FZipArchiveReader is editor only

	{
		// Reads the zip file and see if the contents are correct
		IFileHandle* ZipFile = PlatformFile.OpenRead(*ZipFilePath);
		UTEST_NOT_NULL("Zip File is valid", ZipFile);

		FZipArchiveReader ZipReader{ ZipFile };
		const TArray<FString> FileNames = ZipReader.GetFileNames();
		int32 NbProcessFiles = 0;
		for (const FString& FileName : FileNames)
		{
			// open the source uncompress file 
			UTEST_TRUE("File name doesn't match", FileManager.FileExists(*FileName));

			TUniquePtr<FArchive> UnCompressReader = TUniquePtr<FArchive>(FileManager.CreateFileReader(*FileName));
			UTEST_TRUE("Fail read the uncompress file", UnCompressReader.IsValid());

			// extract the file in the zip archive
			TArray<uint8> CompressData;
			UTEST_TRUE("Try Read File From Zip", ZipReader.TryReadFile(FileName, CompressData));

			TConstArrayView<ANSICHAR> CompressDataView((ANSICHAR*)CompressData.GetData(), CompressData.Num());
			int64 Size = UnCompressReader->TotalSize();
			TArray<uint8> UnCompressData;
			UnCompressData.AddUninitialized(Size);
			UnCompressReader->Serialize(UnCompressData.GetData(), Size);
			UnCompressReader->Close();
			TConstArrayView<ANSICHAR> UnCompressView((ANSICHAR*)UnCompressData.GetData(), UnCompressData.Num());

			FString StringCompressView(CompressDataView);
			FString StringUnCompressView(CompressDataView);
			UTEST_EQUAL("Are Contents the Same", FString{ CompressDataView }, FString{ UnCompressView });
			NbProcessFiles++;
		}
		if (NbProcessFiles == FileNames.Num())
		{
			UE_LOGF(LogAutomationZipArchive, Display, "Test succeded");
		}
	}
#endif // WITH_EDITOR

	return true;
}

#endif // WITH_ENGINE

#if WITH_EDITOR

namespace UE::FileUtilities::Tests
{

struct FHandleState
{
	int32 Destructions = 0;
	bool bFailRead = false;
	bool bShortRead = false;
	bool bFailSeek = false;
	bool bFailSize = false;
};

class FMemoryZipHandle : public IFileHandle
{
public:
	FMemoryZipHandle(TArray<uint8> InBytes, FHandleState& InState)
		: Bytes(MoveTemp(InBytes)), State(InState)
	{
	}
	virtual ~FMemoryZipHandle() override
	{
		++State.Destructions;
	}
	virtual int64 Tell() override
	{
		return Position;
	}
	virtual int64 Size() override
	{
		return State.bFailSize ? -1 : Bytes.Num();
	}
	virtual bool Seek(int64 NewPosition) override
	{
		if (State.bFailSeek || NewPosition < 0 || NewPosition > Bytes.Num())
		{
			return false;
		}
		Position = NewPosition;
		return true;
	}
	virtual bool SeekFromEnd(int64 Offset = 0) override
	{
		return Seek(Bytes.Num() + Offset);
	}
	virtual bool Read(uint8* Destination, int64 Count) override
	{
		if (State.bFailRead || Count < 0 || Count > Bytes.Num() - Position)
		{
			return false;
		}
		if (State.bShortRead && Count > 0)
		{
			--Count;
		}
		FMemory::Memcpy(Destination, Bytes.GetData() + Position, Count);
		Position += Count;
		return true;
	}
	virtual bool ReadAt(uint8* Destination, int64 Count, int64 Offset) override
	{
		return Seek(Offset) && Read(Destination, Count);
	}
	virtual bool Write(const uint8*, int64) override
	{
		return false;
	}
	virtual bool WriteAt(const uint8*, int64, int64) override
	{
		return false;
	}
	virtual bool Flush(bool = false) override
	{
		return false;
	}
	virtual bool Truncate(int64) override
	{
		return false;
	}

private:
	TArray<uint8> Bytes;
	FHandleState& State;
	int64 Position = 0;
};

struct FEntryFixture
{
	TArray<uint8> Name = { 'a' };
	TArray<uint8> Data = { 1, 2, 3 };
	uint16 Flags = 0;
	uint16 Method = 0;
	TOptional<uint32> DeclaredSize;
	TOptional<uint32> DeclaredCompressedSize;
	TOptional<uint32> DeclaredCrc;
};

// Tiny classic ZIPs built field-by-field, including intentionally invalid declarations that a writer would repair.
static TArray<uint8> MakeZip(const TArray<FEntryFixture>& Entries)
{
	TArray<uint8> Bytes;
	auto Put = [&Bytes](uint32 Value, int32 Count)
	{
		for (int32 Byte = 0; Byte < Count; ++Byte)
		{
			Bytes.Add(static_cast<uint8>(Value >> (Byte * 8)));
		}
	};
	auto PutDetails = [&Put](const FEntryFixture& Entry)
	{
		Put(20, 2);
		Put(Entry.Flags, 2);
		Put(Entry.Method, 2);
		Put(0x00210000, 4); // 1980-01-01.
		Put(Entry.DeclaredCrc.Get(FCrc::MemCrc32(Entry.Data.GetData(), Entry.Data.Num())), 4);
		Put(Entry.DeclaredCompressedSize.Get(Entry.Data.Num()), 4);
		Put(Entry.DeclaredSize.Get(Entry.Data.Num()), 4);
		Put(Entry.Name.Num(), 2);
		Put(0, 2);
	};
	TArray<uint32> Offsets;
	for (const FEntryFixture& Entry : Entries)
	{
		Offsets.Add(Bytes.Num());
		Put(0x04034b50, 4);
		PutDetails(Entry);
		Bytes.Append(Entry.Name);
		Bytes.Append(Entry.Data);
	}
	const uint32 DirectoryStart = Bytes.Num();
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FEntryFixture& Entry = Entries[Index];
		Put(0x02014b50, 4);
		Put(20, 2);
		PutDetails(Entry);
		Put(0, 2); // Comment length.
		Put(0, 2); // Disk number.
		Put(0, 2); // Internal attributes.
		Put(0, 4); // External attributes.
		Put(Offsets[Index], 4);
		Bytes.Append(Entry.Name);
	}
	const uint32 DirectorySize = Bytes.Num() - DirectoryStart;
	Put(0x06054b50, 4);
	Put(0, 4);
	Put(Entries.Num(), 2);
	Put(Entries.Num(), 2);
	Put(DirectorySize, 4);
	Put(DirectoryStart, 4);
	Put(0, 2);
	return Bytes;
}

} // namespace UE::FileUtilities::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZipArchiveSecurityTest, "FileUtilities.ZipArchiveSecurity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FZipArchiveSecurityTest::RunTest(const FString& InParameter)
{
	using namespace UE::FileUtilities;
	using namespace UE::FileUtilities::Tests;
	const FEntryFixture Normal;
	const TArray<uint8> ValidZip = MakeZip({ Normal });
	FZipArchiveReaderOptions Strict;
	Strict.bValidateEntries = true;
	auto RejectArchive = [this](const TCHAR* Label, const TArray<uint8>& Bytes,
		const FZipArchiveReaderOptions& Options = FZipArchiveReaderOptions())
	{
		FHandleState State;
		{
			FZipArchiveReader Reader(new FMemoryZipHandle(Bytes, State), Options);
			TestFalse(Label, Reader.IsValid());
			TestTrue(TEXT("Invalid reader exposes no entries"), Reader.GetEntries().IsEmpty());
		}
		TestEqual(TEXT("Rejected source destroyed once"), State.Destructions, 1);
	};
	auto RejectRead = [this](const TCHAR* Label, const FEntryFixture& Entry,
		const FZipArchiveReaderOptions& Options = FZipArchiveReaderOptions())
	{
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Entry }), State), Options);
		TestTrue(TEXT("Corrupt payload has parseable directory"), Reader.IsValid());
		TArray<uint8> Data = { 99 };
		FZipFileMetaData Metadata;
		Metadata.Timestamp = FDateTime::Now();
		TestFalse(Label, Reader.TryReadFile(TEXT("a"), Data, nullptr, &Metadata));
		TestTrue(TEXT("Failure clears output"), Data.IsEmpty());
		TestFalse(TEXT("Failure clears metadata"), Metadata.Timestamp.IsSet());
	};
	{
		FHandleState State;
		{
			FZipArchiveReader Reader(new FMemoryZipHandle(ValidZip, State));
			TestTrue(TEXT("Valid stored ZIP"), Reader.IsValid());
			TestEqual(TEXT("Source retained until reader destruction"), State.Destructions, 0);
			const TArray<FZipArchiveEntry> Entries = Reader.GetEntries();
			if (TestEqual(TEXT("Entry count"), Entries.Num(), 1))
			{
				TestEqual(TEXT("Stable name"), Entries[0].Name, FString(TEXT("a")));
				TestEqual(TEXT("Declared size"), Entries[0].UncompressedSize, uint64(3));
			}
			TArray<uint8> Data;
			TestTrue(TEXT("Valid read"), Reader.TryReadFile(TEXT("a"), Data));
			TestTrue(TEXT("Payload matches"), Data == Normal.Data);
			TestTrue(TEXT("Repeated read"), Reader.TryReadFile(TEXT("a"), Data));
			TestFalse(TEXT("Missing entry"), Reader.TryReadFile(TEXT("missing"), Data));
			TestTrue(TEXT("Missing entry clears output"), Data.IsEmpty());
		}
		TestEqual(TEXT("Successful source destroyed once"), State.Destructions, 1);
	}
	RejectArchive(TEXT("Malformed archive"), { 1, 2, 3 });
	TArray<uint8> Truncated = ValidZip;
	Truncated.Pop();
	RejectArchive(TEXT("Truncated directory"), Truncated);
	RejectArchive(TEXT("Exact duplicate names"), MakeZip({ Normal, Normal }), Strict);
	FEntryFixture Other = Normal;
	Other.Name = { 'A' };
	RejectArchive(TEXT("Case-only duplicate names"), MakeZip({ Normal, Other }), Strict);
	Other.Name.Reset();
	RejectArchive(TEXT("Empty filename"), MakeZip({ Other }), Strict);
	Other = Normal;
	Other.DeclaredCompressedSize = MAX_uint32;
	{
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Other }), State));
		TArray<uint8> Data;
		TestFalse(TEXT("Compressed size beyond archive is rejected before output allocation"), Reader.TryReadFile(TEXT("a"), Data));
		TestEqual(TEXT("Impossible compressed range allocates no output"), Data.GetAllocatedSize(), SIZE_T(0));
	}

	FEntryFixture Bad = Normal;
	Bad.DeclaredCrc = 0;
	RejectRead(TEXT("CRC checked at EOF"), Bad, Strict);
	Bad = Normal;
	Bad.DeclaredSize = 2;
	RejectRead(TEXT("Excess output rejected without draining"), Bad, Strict);
	Bad.DeclaredSize = 4;
	RejectRead(TEXT("Short output rejected"), Bad);
	Bad.DeclaredSize = MAX_int32;
	RejectRead(TEXT("Huge declaration does not preallocate"), Bad);
	{
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Bad }), State));
		TArray<uint8> Data;
		TestFalse(TEXT("Tiny payload cannot satisfy a huge declaration"), Reader.TryReadFile(TEXT("a"), Data));
		TestTrue(TEXT("Tiny input does not cause a large speculative allocation"), Data.GetAllocatedSize() < 1024 * 1024);
	}
	Bad = Normal;
	Bad.Method = 8;
	Bad.Data = { 0x07 }; // Reserved DEFLATE block type.
	RejectRead(TEXT("Malformed compressed stream"), Bad);
	Bad = Normal;
	Bad.Data.Reset();
	Bad.DeclaredCrc = 1;
	RejectRead(TEXT("Empty payload CRC is checked"), Bad, Strict);
	Bad.DeclaredCrc = 0;
	Bad.Flags = 1;
	RejectRead(TEXT("Empty encrypted entry is not silently accepted"), Bad);
	Bad.Flags = 0;
	Bad.Method = MAX_uint16;
	RejectRead(TEXT("Empty entry with unsupported compression is rejected"), Bad);
	{
		FHandleState State;
		FEntryFixture Empty;
		Empty.Data.Reset();
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Empty }), State));
		TArray<uint8> Data = { 99 };
		FZipFileMetaData Metadata;
		TestTrue(TEXT("Valid empty entry"), Reader.TryReadFile(TEXT("a"), Data, nullptr, &Metadata));
		TestTrue(TEXT("Empty output"), Data.IsEmpty());
		TestTrue(TEXT("Empty entry metadata populated"), Metadata.Timestamp.IsSet());
	}

	{
		FEntryFixture EmptyDeflate;
		EmptyDeflate.Method = 8;
		EmptyDeflate.Data = { 0x03, 0x00 }; // Final fixed-Huffman block containing only end-of-block.
		EmptyDeflate.DeclaredSize = 0;
		EmptyDeflate.DeclaredCrc = 0;
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ EmptyDeflate }), State));
		TArray<uint8> Data;
		TestTrue(TEXT("Empty DEFLATE stream needs no output allocation"), Reader.TryReadFile(TEXT("a"), Data));
		TestTrue(TEXT("Empty DEFLATE output remains empty"), Data.IsEmpty());
	}
	Bad = Normal;
	Bad.Data.Reset();
	Bad.DeclaredSize = 1;
	Bad.DeclaredCrc = 0;
	RejectRead(TEXT("Zero input hint with nonzero output fails without zero-capacity growth"), Bad);

	for (int32 FixtureIndex = 0; FixtureIndex < 3; ++FixtureIndex)
	{
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(256 * 1024);
		uint32 RandomState = 0x12345678;
		for (int32 ByteIndex = 0; ByteIndex < Payload.Num(); ++ByteIndex)
		{
			RandomState ^= RandomState << 13;
			RandomState ^= RandomState >> 17;
			RandomState ^= RandomState << 5;
			Payload[ByteIndex] = FixtureIndex == 2 || ByteIndex % 4 == 0 ? 0 : static_cast<uint8>(RandomState);
		}
		FEntryFixture Entry;
		Entry.DeclaredSize = Payload.Num();
		Entry.DeclaredCrc = FCrc::MemCrc32(Payload.GetData(), Payload.Num());
		if (FixtureIndex == 0)
		{
			Entry.Data = Payload;
		}
		else
		{
			Entry.Method = 8;
			// ZIP uses raw DEFLATE, without the zlib wrapper.
			constexpr int32 RawDeflateWindowBits = -15;
			int32 CompressedSize = FCompression::CompressMemoryBound(NAME_Zlib, Payload.Num(), COMPRESS_NoFlags, RawDeflateWindowBits);
			Entry.Data.SetNumUninitialized(CompressedSize);
			if (!TestTrue(TEXT("Create native DEFLATE fixture"), FCompression::CompressMemory(NAME_Zlib, Entry.Data.GetData(),
				CompressedSize, Payload.GetData(), Payload.Num(), COMPRESS_NoFlags, RawDeflateWindowBits)))
			{
				return false;
			}
			Entry.Data.SetNum(CompressedSize);
			if (FixtureIndex == 1)
			{
				TestTrue(TEXT("Moderate compression fits in twice the input size"), CompressedSize * 2 >= Payload.Num());
			}
			else
			{
				TestTrue(TEXT("High compression requires geometric output growth"), CompressedSize * 2 < Payload.Num());
			}
		}
		FZipArchiveReaderOptions ReadOptions;
		ReadOptions.MaxEntrySize = Payload.Num();
		ReadOptions.MaxTotalUncompressedSize = Payload.Num();
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Entry }), State), ReadOptions);
		TArray<uint8> Data;
		TestTrue(TEXT("Read stored or DEFLATE data at the exact output limit"), Reader.TryReadFile(TEXT("a"), Data));
		TestTrue(TEXT("Direct decompression produces the original bytes"), Data == Payload);
		TestTrue(TEXT("Repeat read reuses output storage correctly"), Reader.TryReadFile(TEXT("a"), Data));
		TestTrue(TEXT("Repeated decompression preserves the exact output length"), Data == Payload);
	}

	FZipArchiveReaderOptions Options;
	Options.MaxArchiveSize = ValidZip.Num() - 1;
	RejectArchive(TEXT("Archive byte budget"), ValidZip, Options);
	Options = {};
	Options.MaxEntries = 0;
	RejectArchive(TEXT("Entry count budget"), ValidZip, Options);
	Options = {};
	Options.MaxEntrySize = 2;
	RejectArchive(TEXT("Per-entry byte budget"), ValidZip, Options);
	Options = {};
	Options.MaxTotalUncompressedSize = 5;
	Other = Normal;
	Other.Name = { 'b' };
	RejectArchive(TEXT("Aggregate byte budget"), MakeZip({ Normal, Other }), Options);
	{
		FHandleState State;
		Options.MaxArchiveSize = ValidZip.Num();
		Options.MaxEntries = 1;
		Options.MaxEntrySize = 3;
		Options.MaxTotalUncompressedSize = 3;
		FZipArchiveReader Reader(new FMemoryZipHandle(ValidZip, State), Options);
		TestTrue(TEXT("Exact budget boundary accepted"), Reader.IsValid());
	}
	for (int32 Failure = 0; Failure < 4; ++Failure)
	{
		FHandleState State;
		State.bFailRead = Failure == 0;
		State.bFailSeek = Failure == 1;
		State.bFailSize = Failure == 2;
		State.bShortRead = Failure == 3;
		{
			FZipArchiveReader Reader(new FMemoryZipHandle(ValidZip, State));
			TestFalse(TEXT("Source I/O failure rejects open"), Reader.IsValid());
		}
		TestEqual(TEXT("Failed I/O source destroyed once"), State.Destructions, 1);
	}
	for (int32 Failure = 0; Failure < 3; ++Failure)
	{
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(ValidZip, State));
		State.bFailRead = Failure == 0;
		State.bFailSeek = Failure == 1;
		State.bShortRead = Failure == 2;
		TArray<uint8> Data = { 99 };
		TestFalse(TEXT("Payload I/O failure"), Reader.TryReadFile(TEXT("a"), Data));
		TestTrue(TEXT("Payload I/O failure clears output"), Data.IsEmpty());
	}
	FEntryFixture Utf8 = Normal;
	Utf8.Flags = 0x0800;
	Utf8.Name = { 0xc3, 0xa9 };
	FEntryFixture Cp437 = Normal;
	Cp437.Name = { 0x82 };
	for (const FEntryFixture& Entry : { Utf8, Cp437 })
	{
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Entry }), State));
		TestTrue(TEXT("ZIP filename encoding accepted"), Reader.IsValid());
		TArray<uint8> Data;
		TestTrue(TEXT("Filename decoded to Unicode"), Reader.TryReadFile(TEXT("\u00e9"), Data));
	}
	RejectArchive(TEXT("Decoded UTF8/CP437 collision"), MakeZip({ Utf8, Cp437 }), Strict);
	Utf8.Name = { 0xc0, 0xaf };
	RejectArchive(TEXT("Overlong UTF8 rejected"), MakeZip({ Utf8 }), Strict);
	Utf8.Name = { 0xed, 0xa0, 0x80 };
	RejectArchive(TEXT("UTF8 surrogate rejected"), MakeZip({ Utf8 }), Strict);

	// Without bValidateEntries the reader keeps its long-standing behavior for archives that are not strictly valid.
	{
		FEntryFixture Second = Normal;
		Second.Data = { 4, 5 };
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ Normal, Second }), State));
		TestTrue(TEXT("Duplicate names accepted by default"), Reader.IsValid());
		TArray<uint8> Data;
		TestTrue(TEXT("Duplicate name reads the last entry"), Reader.TryReadFile(TEXT("a"), Data) && Data == Second.Data);
	}
	{
		FEntryFixture WrongCrc = Normal;
		WrongCrc.DeclaredCrc = 0;
		FHandleState State;
		FZipArchiveReader Reader(new FMemoryZipHandle(MakeZip({ WrongCrc }), State));
		TArray<uint8> Data;
		TestTrue(TEXT("CRC not checked by default"), Reader.TryReadFile(TEXT("a"), Data) && Data == Normal.Data);
	}
	return true;
}

#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS