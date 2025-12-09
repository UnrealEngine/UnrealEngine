// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorldFoldersImplementation.h"

/**
 * Class handling a list of transient actor folders of a world
 * This class is reserved for low-level Engine use, therefore all APIs are marked UE_INTERNAL.
 * The public, non-engine API for Folder operations is through the FActorFolders struct.
 */
class UE_INTERNAL FWorldTransientFolders : public FWorldFoldersImplementation
{
	typedef FWorldFoldersImplementation Super;

public:
	FWorldTransientFolders(UWorldFolders& Owner) : Super(Owner) {}
	~FWorldTransientFolders() = default;

	//~ Begin FWorldFoldersImplementation
	virtual bool RenameFolder(const FFolder& InOldFolder, const FFolder& InNewFolder) override;
	//~ End FWorldFoldersImplementation
};
