// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/EnumClassFlags.h"

namespace UE::PackageName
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
ENUM_CLASS_FLAGS(EMountFlags);

class FMountPoint
{
public:
	FMountPoint(FString&& InRootPath, FString&& InContentPathRelative,
		FString&& InContentPathAbsolute, EMountFlags Flags);

	/** The LongPackageName path(e.g., "/Engine/") */
	const FString& GetRootPath() const;
	/** The LocalPath relative path(e.g., "../../../Engine/Content/") */
	const FString& GetContentPathRelative() const;
	/** The LocalPath absolute path */
	const FString& GetContentPathAbsolute() const;

	/** Whether the mountpoint was created by InsertMountPoint and can be removed by RemoveMountPoint. */
	bool IsRemovable() const;
	/** Whether new Packages can be saved into the mountpoint. */
	bool IsReadOnly() const;
	/** Whether this mountpoint is the same RootPath as another mountpoint but bound to a different ContentPath. */
	bool IsAlias() const;

private:
	const FString RootPath;
	const FString ContentPathRelative;
	const FString ContentPathAbsolute;
	const bool bRemovable : 1;
	const bool bReadOnly : 1;
	const bool bAlias : 1;
};


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////


inline const FString& FMountPoint::GetRootPath() const
{
	return RootPath;
}

inline const FString& FMountPoint::GetContentPathRelative() const
{
	return ContentPathRelative;
}

inline const FString& FMountPoint::GetContentPathAbsolute() const
{
	return ContentPathAbsolute;
}

inline bool FMountPoint::IsRemovable() const
{
	return bRemovable;
}

inline bool FMountPoint::IsReadOnly() const
{
	return bReadOnly;
}

inline bool FMountPoint::IsAlias() const
{
	return bAlias;
}

} // namespace UE::PackageName