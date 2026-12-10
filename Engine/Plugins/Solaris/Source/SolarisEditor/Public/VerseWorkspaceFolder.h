// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

/** Describes a workspace folder (content dir, asset dir, or digest package) */
struct FVerseWorkspaceFolder
{
	/** Package name (e.g., "MyProject", "Fortnite") */
	FString Name;

	/** Absolute disk path to the folder */
	FString DiskPath;

	/** Verse module path (e.g., "/fortnite.com/devices") */
	FString VersePath;

	/** True if the folder's underlying source isn't user-editable (asset companions, missing on-disk source) */
	bool bIsReadOnly = false;

	bool operator==(const FVerseWorkspaceFolder& Other) const
	{
		return Name == Other.Name && DiskPath == Other.DiskPath && VersePath == Other.VersePath && bIsReadOnly == Other.bIsReadOnly;
	}
};
