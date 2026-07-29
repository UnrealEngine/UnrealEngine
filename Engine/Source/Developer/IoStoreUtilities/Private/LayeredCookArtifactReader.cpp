// Copyright Epic Games, Inc. All Rights Reserved.

#include "LayeredCookArtifactReader.h"

#include "HAL/CriticalSection.h"
#include "Misc/ScopeRWLock.h"

void FLayeredCookArtifactReader::AddLayer(TSharedRef<UE::Cook::ICookArtifactReader> InLayer)
{
	Layers.AddUnique(InLayer);
}

bool FLayeredCookArtifactReader::RemoveLayer(TSharedRef<UE::Cook::ICookArtifactReader> InLayer)
{
	return Layers.Remove(InLayer) > 0;
}

void FLayeredCookArtifactReader::EmptyLayers()
{
	Layers.Empty();
}

bool FLayeredCookArtifactReader::FileExists(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		if (Layer->FileExists(Filename))
		{
			return true;
		}
	}
	return false;
}

int64 FLayeredCookArtifactReader::FileSize(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		int64 Size = Layer->FileSize(Filename);
		if (Size >= 0)
		{
			return Size;
		}
	}

	return -1;
}

IFileHandle* FLayeredCookArtifactReader::OpenRead(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		if (IFileHandle* File = Layer->OpenRead(Filename))
		{
			return File;
		}
	}
	return nullptr;
}

bool FLayeredCookArtifactReader::Delete(const TCHAR* Filename)
{
	bool Success = false;

	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		Success |= Layer->Delete(Filename);
	}

	return Success;
}

bool FLayeredCookArtifactReader::DirectoryExists(const TCHAR* Directory)
{
	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		if (Layer->DirectoryExists(Directory))
		{
			return true;
		}
	}

	return false;
}

bool FLayeredCookArtifactReader::DeleteDirectory(const TCHAR* Directory, bool bRequireExists, bool bTree)
{
	if (!DirectoryExists(Directory))
	{
		return !bRequireExists;
	}

	bool Success = true;

	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		Success &= Layer->DeleteDirectory(Directory, false /* bRequireExists */, bTree);
	}

	return Success;
}

TOptional<FIoHash> FLayeredCookArtifactReader::GetStorageServerHash(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		TOptional<FIoHash> Hash = Layer->GetStorageServerHash(Filename);
		if (Hash)
		{
			return Hash;
		}
	}

	return {};
}

bool FLayeredCookArtifactReader::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	TMap<FString, bool> Entries;
	FMergingVisitor MergingVisitor(Entries);
	bool bRetVal = false;

	for (const TSharedRef<UE::Cook::ICookArtifactReader>& Layer : Layers)
	{
		bRetVal |= Layer->IterateDirectory(Directory, MergingVisitor);
	}

	for (const TPair<FString, bool>& Entry : Entries)
	{
		if (!Visitor.CallShouldVisitAndVisit(*Entry.Key, Entry.Value))
		{
			return  bRetVal;
		}
	}
	return bRetVal;
}
