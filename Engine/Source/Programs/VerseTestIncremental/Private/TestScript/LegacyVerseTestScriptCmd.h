// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "uLang/Common/Text/UTF8String.h"

namespace VerseLegacy
{
	/**
	 * Runs one .versetest file, or every one under a directory, through the Legacy compiler copy.
	 * Front end only. The packages of the project at EnvironmentProjectPath are what the tests compile against.
	 */
	bool RunTestScripts(const uLang::CUTF8String& EnvironmentProjectPath, const uLang::CUTF8String& FileOrDirectoryPath, bool bVerbose);
}
