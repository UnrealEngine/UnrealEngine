// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Folder.h"

#include "ActorFolderColumns.generated.h"

/**
 * Column that stores a constructed FFolder
 */
UE_EXPERIMENTAL(5.8, "The TEDS+Folders integration is experimental and the API subject to change.")
USTRUCT(meta = (DisplayName = "FFolder compatibility"))
struct FFolderCompatibilityColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	FFolder Folder;
};