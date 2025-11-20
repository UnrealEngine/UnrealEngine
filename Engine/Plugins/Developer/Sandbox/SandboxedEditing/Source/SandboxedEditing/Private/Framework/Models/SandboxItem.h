// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::SandboxedEditing
{
/** Describes a sandbox. */
struct FSandboxItem
{
	/** Name the user has given the sandbox. May not be unique (but usually is). */
	FString Name;

	/** Description the user has given the sandbox. */
	FString Description;

	/** Path to the root of the sandbox directory. Unique for every sandbox. */
	FString SandboxRoot;

	FSandboxItem() = default;
	explicit FSandboxItem(FString InName, FString InDescription, FString InDirectoryPath)
		: Name(MoveTemp(InName))
		, Description(MoveTemp(InDescription))
		, SandboxRoot(MoveTemp(InDirectoryPath))
	{}

	friend bool operator<(const FSandboxItem& Left, const FSandboxItem& Right)
	{
		return Left.Name < Right.Name;
	}
};
}
