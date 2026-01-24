// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/EnumClassFlags.h"

struct FMountPoint
{
	enum class EMountFlags
	{
		Removable = 0x1,
		NotRemovable = 0x0,
		ReadOnly = 0x2,
		NotReadOnly = 0x0,
		Alias = 0x4,
		NotAlias = 0x0,
	};

	/** The LongPackageName path(e.g., "/Engine/") */
	const FString RootPath;

	/** The LocalPath relative path(e.g., "../../../Engine/Content/") */
	const FString ContentPathRelative;

	/** The LocalPath absolute path */
	const FString ContentPathAbsolute;

	/** Whether the mountpoint was created by InsertMountPoint and can be removed by RemoveMountPoint. */
	const bool bRemovable : 1;

	/** Whether new Packages can be saved into the mountpoint. */
	const bool bReadOnly : 1;

	/** Whether this mountpoint is the same RootPath as another mountpoint but bound to a different ContentPath. */
	const bool bAlias : 1;

	FMountPoint(FString&& InRootPath, FString&& InContentPathRelative,
		FString&& InContentPathAbsolute, EMountFlags Flags);
};
ENUM_CLASS_FLAGS(FMountPoint::EMountFlags);
