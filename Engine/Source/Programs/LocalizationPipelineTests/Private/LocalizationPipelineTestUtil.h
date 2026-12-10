// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

namespace UE::Localization::Pipeline::Tests
{

/** A scratch directory that deletes itself and everything under it. These tests write config and .po files to
 * exercise code that only works in terms of files on disk; a directory each keeps one case out of another's way. */
class FScopedTestDirectory
{
public:
	FScopedTestDirectory();
	~FScopedTestDirectory();

	FScopedTestDirectory(const FScopedTestDirectory&) = delete;
	FScopedTestDirectory& operator=(const FScopedTestDirectory&) = delete;

	const FString& GetPath() const
	{
		return Path;
	}

private:
	FString Path;
};

/** Writes a file, creating any directories it needs. Newlines are written as given. */
bool WriteTestFile(const FString& FilePath, const FString& Contents);

}
