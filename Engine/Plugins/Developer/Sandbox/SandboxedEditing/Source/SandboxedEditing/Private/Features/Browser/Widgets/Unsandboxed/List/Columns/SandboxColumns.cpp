// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxColumns.h"

#include "LastModifiedSandboxColumn.h"
#include "NameSandboxColumn.h"
#include "VersionSandboxColumn.h"

namespace UE::SandboxedEditing
{
TMap<FName, FSandboxColumnInfo> MakeBuiltInColumns()
{
	const TSharedRef<FNameSandboxColumn> Name = MakeShared<FNameSandboxColumn>();
	const TSharedRef<FVersionSandboxColumn> Version = MakeShared<FVersionSandboxColumn>();
	const TSharedRef<FLastModifiedSandboxColumn> LastModified = MakeShared<FLastModifiedSandboxColumn>();
	const TMap<FName, FSandboxColumnInfo> Result
	{
		{ NameSandboxColumn, FSandboxColumnInfo(Name, Name) },
		{ VersionSandboxNameColumn, FSandboxColumnInfo(Version, Version) },
		{ LastModifiedSandboxColumn, FSandboxColumnInfo(LastModified, LastModified) }
	};
	return Result;
}
}
