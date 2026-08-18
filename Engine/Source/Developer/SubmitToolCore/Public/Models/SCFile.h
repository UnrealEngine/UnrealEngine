// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Misc/Paths.h"
#include "SCFile.generated.h"

UENUM()
enum ESCFileState : int64
{
	Edit,
	Add,
	Delete,
	Integrate,
	Unknown
};

class FSCFile final : public TSharedFromThis<class FSCFile, ESPMode::ThreadSafe>
{
public:
	FSCFile(const FString& InFilename, const FString& InDepotPath, ESCFileState InState, const FString& InFileType = FString())
	: Filename(InFilename)
	, DepotPath(InDepotPath)
	, FileType(InFileType)
	, State(InState)
	{
		FPaths::NormalizeFilename(Filename);
		FPaths::NormalizeFilename(DepotPath);
	}
	~FSCFile() {}

	const FString& GetFilename() const { return Filename; }
	const FString& GetDepotPath() const { return DepotPath; }
	const FString& GetFileType() const { return FileType; }
	ESCFileState GetState() const { return State; }
	void UpdateState(ESCFileState NewState) { State = NewState; }
	void UpdateFilename(const FString& NewFilename) { Filename = NewFilename; }
	void UpdateFileType(const FString& NewFileType) { FileType = NewFileType; }

	bool IsAdded() const { return State == ESCFileState::Add; };
	bool IsCheckedOut() const { return State == ESCFileState::Edit || State == ESCFileState::Unknown; }
	bool IsIntegrate() const { return State == ESCFileState::Integrate; }	
	bool IsDeleted() const { return State == ESCFileState::Delete; }

	// p4's stored digest only equals a raw local MD5 for binary without keyword expansion.
	bool CanCompareLocalMD5() const
	{
		int32 PlusIndex = INDEX_NONE;
		const bool bHasModifiers = FileType.FindChar(TCHAR('+'), PlusIndex);

		if (!(bHasModifiers ? FileType.Left(PlusIndex) : FileType).Equals(TEXT("binary"), ESearchCase::CaseSensitive))
		{
			return false;
		}

		return !bHasModifiers || !FileType.RightChop(PlusIndex + 1).Contains(TEXT("k"), ESearchCase::IgnoreCase);
	}

private:
	FString Filename;
	FString DepotPath;
	FString FileType;
	ESCFileState State;
};

using FSCFileRef = TSharedRef<FSCFile, ESPMode::ThreadSafe>;
