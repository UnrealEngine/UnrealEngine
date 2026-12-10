// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LayeredCookArtifactView.h"

#include "HAL/CriticalSection.h"
#include "Misc/ScopeRWLock.h"

void FLayeredCookArtifactView::AddLayer(TSharedRef<UE::Cook::ICookArtifactView> InLayer)
{
	Layers.AddUnique(InLayer);
}

bool FLayeredCookArtifactView::RemoveLayer(TSharedRef<UE::Cook::ICookArtifactView> InLayer)
{
	return Layers.Remove(InLayer) > 0;
}

void FLayeredCookArtifactView::EmptyLayers()
{
	Layers.Empty();
}

bool FLayeredCookArtifactView::FileExists(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		if (Layer->FileExists(Filename))
		{
			return true;
		}
	}
	return false;
}

int64 FLayeredCookArtifactView::FileSize(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		int64 Size = Layer->FileSize(Filename);
		if (Size >= 0)
		{
			return Size;
		}
	}

	return -1;
}

IFileHandle* FLayeredCookArtifactView::OpenRead(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		if (IFileHandle* File = Layer->OpenRead(Filename))
		{
			return File;
		}
	}
	return nullptr;
}

bool FLayeredCookArtifactView::Delete(const TCHAR* Filename)
{
	bool Success = false;

	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		Success |= Layer->Delete(Filename);
	}

	return Success;
}

bool FLayeredCookArtifactView::DirectoryExists(const TCHAR* Directory)
{
	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		if (Layer->DirectoryExists(Directory))
		{
			return true;
		}
	}

	return false;
}

bool FLayeredCookArtifactView::DeleteDirectory(const TCHAR* Directory, bool bRequireExists, bool bTree)
{
	if (!DirectoryExists(Directory))
	{
		return !bRequireExists;
	}

	bool Success = true;

	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		Success &= Layer->DeleteDirectory(Directory, false /* bRequireExists */, bTree);
	}

	return Success;
}

TOptional<FIoHash> FLayeredCookArtifactView::GetStorageServerHash(const TCHAR* Filename)
{
	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
	{
		TOptional<FIoHash> Hash = Layer->GetStorageServerHash(Filename);
		if (Hash)
		{
			return Hash;
		}
	}

	return {};
}

bool FLayeredCookArtifactView::IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor)
{
	TMap<FString, bool> Entries;
	FMergingVisitor MergingVisitor(Entries);
	bool bRetVal = false;

	for (const TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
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
