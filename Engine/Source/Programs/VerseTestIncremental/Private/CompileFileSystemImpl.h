// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"
#include "CompileFileSystem.h"
#include "FileQueries.h"

#include "Containers/StringConv.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/SourceProject/IFileSystem.h"

#include <atomic>

struct FFileSystemCounters
{
	uint64 NumFileReads = 0;
	uint64 NumBytesRead = 0;
	uint64 NumDirectoryScans = 0;
	uint64 NumExistenceChecks = 0;

	FFileSystemCounters operator-(const FFileSystemCounters& Other) const
	{
		return FFileSystemCounters{
			NumFileReads - Other.NumFileReads,
			NumBytesRead - Other.NumBytesRead,
			NumDirectoryScans - Other.NumDirectoryScans,
			NumExistenceChecks - Other.NumExistenceChecks};
	}
};

class FCompileFileSystem final : public uLang::IFileSystem, public ICompileFileSystem
{
public:
	explicit FCompileFileSystem(const uLang::TSRef<uLang::IFileSystem>& InInner)
		: Inner(InInner)
	{
	}

	FFileSystemCounters GetCounters() const
	{
		return FFileSystemCounters{NumFileReads.load(), NumBytesRead.load(), NumDirectoryScans.load(), NumExistenceChecks.load()};
	}

	virtual bool IterateDirectory(const char* Directory, bool bRecurse, const CFileDirectoryVisitor& Visitor, bool bIsVisitorThreadSafe = false) override
	{
		++NumDirectoryScans;
		return Inner->IterateDirectory(Directory, bRecurse, Visitor, bIsVisitorThreadSafe);
	}

	// Runs a ReadFileQuery sub-query
	virtual bool FileRead(const char* FilePath, const CFileMemAllocator& Allocator) override
	{
		checkf(GCurrentCompileContext != nullptr, TEXT("FCompileFileSystem::FileRead called outside a query."));

		const TCompileHandle<FFileContents> Handle = GCurrentCompileContext->Execute(ReadFileQuery, uLang::CUTF8String(FilePath));
		const FFileContents* Contents = Handle.Get();
		if (!Contents->bValid)
		{
			return false;
		}

		if (!Contents->Bytes.IsEmpty())
		{
			FMemory::Memcpy(Allocator(static_cast<size_t>(Contents->Bytes.Num())), Contents->Bytes.GetData(), Contents->Bytes.Num());
		}
		return true;
	}

	// The actual read, used by ReadFileQuery
	virtual TValueOrError<TArray<uint8>, FString> ReadFile(const uLang::CUTF8String& Filename) override
	{
		++NumFileReads;

		// Not called when the file is empty.
		TArray<uint8> Bytes;
		const bool bRead = Inner->FileRead(Filename.AsCString(), [&Bytes](size_t NumBytes) -> void*
		{
			Bytes.SetNumUninitialized(static_cast<int32>(NumBytes));
			return Bytes.GetData();
		});

		if (!bRead)
		{
			return MakeError(FString::Printf(TEXT("Could not open `%s`."), UTF8_TO_TCHAR(Filename.AsCString())));
		}

		NumBytesRead += static_cast<uint64>(Bytes.Num());
		return MakeValue(MoveTemp(Bytes));
	}

	virtual bool FileWrite(const char* FilePath, const char* Output, const size_t ByteSize, const EWriteFlags WriteFlags = EWriteFlags::None) override
	{
		return Inner->FileWrite(FilePath, Output, ByteSize, WriteFlags);
	}

	virtual bool DeleteFile(const char* FilePath) override { return Inner->DeleteFile(FilePath); }
	virtual bool IsFileNewer(const char* FilePath, const char* ComparisonPath) override { return Inner->IsFileNewer(FilePath, ComparisonPath); }
	virtual bool CopyFile(const char* SourcePath, const char* DestinationPath) override { return Inner->CopyFile(SourcePath, DestinationPath); }

	virtual bool DoesFileExist(const char* FilePath) override
	{
		++NumExistenceChecks;
		return Inner->DoesFileExist(FilePath);
	}

	virtual bool GetFilenameOnDisk(const char* FilePath, uLang::CUTF8String& OutFilenameOnDisk) override { return Inner->GetFilenameOnDisk(FilePath, OutFilenameOnDisk); }
	virtual bool CreateDirectory(const char* DirPath) override { return Inner->CreateDirectory(DirPath); }
	virtual bool DeleteDirectory(const char* DirPath) override { return Inner->DeleteDirectory(DirPath); }

	virtual bool DoesDirectoryExist(const char* DirPath) override
	{
		++NumExistenceChecks;
		return Inner->DoesDirectoryExist(DirPath);
	}

	virtual bool FindTempDir(uLang::CUTF8String& OutDir) const override { return Inner->FindTempDir(OutDir); }
	virtual bool MakeTempFile(uLang::CUTF8String& OutFilename) override { return Inner->MakeTempFile(OutFilename); }
	virtual bool GetCurrentWorkingDirectory(uLang::CUTF8String& OutWorkingDirectory) override { return Inner->GetCurrentWorkingDirectory(OutWorkingDirectory); }
	virtual bool SetCurrentWorkingDirectory(const char* DirPath) override { return Inner->SetCurrentWorkingDirectory(DirPath); }
	virtual bool IsReadOnly(const char* Filename) override { return Inner->IsReadOnly(Filename); }
	virtual bool SetReadOnly(const char* Filename, const bool bReadOnly) override { return Inner->SetReadOnly(Filename, bReadOnly); }

private:
	uLang::TSRef<uLang::IFileSystem> Inner;

	std::atomic<uint64> NumFileReads{0};
	std::atomic<uint64> NumBytesRead{0};
	std::atomic<uint64> NumDirectoryScans{0};
	std::atomic<uint64> NumExistenceChecks{0};
};
