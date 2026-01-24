// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountPointPrivate.h"

namespace UE::PackageName
{

FMountPoint::FMountPoint(FString&& InRootPath, FString&& InContentPathRelative,
	FString&& InContentPathAbsolute, EMountFlags Flags)
	: RootPath(MoveTemp(InRootPath))
	, ContentPathRelative(MoveTemp(InContentPathRelative))
	, ContentPathAbsolute(MoveTemp(InContentPathAbsolute))
	, bRemovable(!!(Flags & EMountFlags::Removable))
	, bReadOnly(!!(Flags & EMountFlags::ReadOnly))
	, bAlias(!!(Flags & EMountFlags::Alias))
{
}

}