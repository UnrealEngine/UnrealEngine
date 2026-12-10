// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "QueryEngine/FileQueries.h"
#include "QueryEngine/QueryContext.h"
#include "QueryEngine/QueryFileSystem.h"

#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/SourceProject/IFileSystem.h"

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

class FQueryFileSystem final : public VerseLegacy::IFileSystem, public IQueryFileSystem
{
public:
	explicit FQueryFileSystem(const uLang::TSRef<VerseLegacy::IFileSystem>& InInner)
		: Inner(InInner)
	{
	}

	FFileSystemCounters GetCounters() const
	{
		return FFileSystemCounters{NumFileReads.load(), NumBytesRead.load(), NumDirectoryScans.load(), NumExistenceChecks.load()};
	}

	// A file under BaseDirectory is read from the same relative path under OverlayDirectory, if it exists there.
	// Only the read is redirected: directory scans and existence checks see BaseDirectory alone.
	void SetOverlay(const uLang::CUTF8String& BaseDirectory, const uLang::CUTF8String& OverlayDirectory)
	{
		OverlayBase = BaseDirectory;
		Overlay = OverlayDirectory;
	}

	bool HasOverlay() const { return Overlay.IsFilled(); }

	void ClearOverlay()
	{
		OverlayBase.Reset();
		Overlay.Reset();
	}

	// Goes through the directory queries
	virtual bool IterateDirectory(const char* Directory, bool bRecurse, const CFileDirectoryVisitor& Visitor, bool bIsVisitorThreadSafe = false) override
	{
		checkf(GCurrentQueryContext != nullptr, TEXT("FQueryFileSystem::IterateDirectory called outside a query."));

		const FDirectoryListing* Listing = GCurrentQueryContext->ListDirectory(uLang::CUTF8String(Directory), bRecurse).Get();
		if (Listing == nullptr)
		{
			return false;
		}

		for (const FDirectoryEntry& Entry : Listing->Entries)
		{
			if (!Visitor(Entry.Name.AsCString(), Entry.DirPath.AsCString(), Entry.bIsDirectory))
			{
				break;
			}
		}
		return true;
	}

	// The actual scan, used by the directory queries
	virtual bool ScanDirectory(const uLang::CUTF8String& Directory, bool bRecurse, EFileAccess Access, FDirectoryVisitor Visitor) override
	{
		NumDirectoryScans += Access == EFileAccess::Contents ? 1 : 0;
		return Inner->IterateDirectory(Directory.AsCString(), bRecurse, [&Visitor](const char* Name, const char* DirPath, bool bIsDirectory)
		{
			Visitor(Name, DirPath, bIsDirectory);
			return true;
		});
	}

	// Goes through the file queries
	virtual bool FileRead(const char* FilePath, const CFileMemAllocator& Allocator) override
	{
		checkf(GCurrentQueryContext != nullptr, TEXT("FQueryFileSystem::FileRead called outside a query."));

		const TQueryHandleUntyped Contents = GCurrentQueryContext->ReadFile(uLang::CUTF8String(FilePath));
		if (Contents.IsEmpty())
		{
			return false;
		}

		const FMemoryView Bytes = Contents.GetBytes();
		if (!Bytes.IsEmpty())
		{
			FMemory::Memcpy(Allocator(static_cast<size_t>(Bytes.GetSize())), Bytes.GetData(), Bytes.GetSize());
		}
		return true;
	}

	// The actual read, used by the file queries
	virtual bool ReadFile(const uLang::CUTF8String& Filename, EFileAccess Access, FAllocator Allocator) override
	{
		const bool bCounted = Access == EFileAccess::Contents;
		NumFileReads += bCounted ? 1 : 0;

		const uLang::CUTF8String OverlayFilename = GetOverlayFilename(Filename);
		const uLang::CUTF8String& PhysicalFilename = OverlayFilename.IsFilled() ? OverlayFilename : Filename;

		return Inner->FileRead(PhysicalFilename.AsCString(), [this, &Allocator, bCounted](size_t NumBytes) -> void*
		{
			NumBytesRead += bCounted ? static_cast<uint64>(NumBytes) : 0;
			return Allocator(static_cast<uint64>(NumBytes));
		});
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
	// Empty if Filename has no file in the overlay
	uLang::CUTF8String GetOverlayFilename(const uLang::CUTF8String& Filename) const
	{
		const uLang::CUTF8StringView FilenameView = Filename.ToStringView();
		if (Overlay.IsEmpty() || !FilenameView.StartsWith(OverlayBase.ToStringView()))
		{
			return uLang::CUTF8String();
		}

		const uLang::CUTF8String Candidate = uLang::FilePathUtils::CombinePaths(Overlay.ToStringView(), FilenameView.SubViewTrimBegin(OverlayBase.ByteLen()));
		return Inner->DoesFileExist(Candidate.AsCString()) ? Candidate : uLang::CUTF8String();
	}

	uLang::TSRef<VerseLegacy::IFileSystem> Inner;

	// Both end with a slash, or both are empty.
	uLang::CUTF8String OverlayBase;
	uLang::CUTF8String Overlay;

	std::atomic<uint64> NumFileReads{0};
	std::atomic<uint64> NumBytesRead{0};
	std::atomic<uint64> NumDirectoryScans{0};
	std::atomic<uint64> NumExistenceChecks{0};
};
