// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookArtifactReader.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"

class FArchive;

class FCookArtifactReaderCommon
	: public UE::Cook::ICookArtifactReader
{
public:
	virtual ~FCookArtifactReaderCommon() = default;

	// Utilities
	IOSTOREUTILITIES_API FArchive* CreateFileReader(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool IterateDirectoryRecursively(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
	IOSTOREUTILITIES_API void FindFiles(TArray<FString>& Result, const TCHAR* Filename, bool Files, bool Directories) override;
	IOSTOREUTILITIES_API void FindFiles(TArray<FString>& FoundFiles, const TCHAR* Directory, const TCHAR* FileExtension = nullptr) override;
};

// Helper class for artifact readers that need to iterate a lower level and potentially
// perform some filtering/merging of found entries before surfacing them
class FMergingVisitor : public IPlatformFile::FDirectoryVisitor
{
public:
	FRWLock FoundEntriesLock;
	TMap<FString, bool>& FoundEntries;
	FMergingVisitor(TMap<FString, bool>& InFoundEntries);
	virtual bool Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory) override;
};