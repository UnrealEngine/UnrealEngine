// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Culture.h"

namespace UE::Documentation
{
	/**
	 * Look up a documentation URL for the given config key in GEditorIni. On external builds (neither internal
	 * nor Perforce) the "UnrealEd.URLOverrides" section is consulted first; all builds then fall back to
	 * "UnrealEd.URLs". Returns true if a URL was found.
	 */
	bool GetDocumentationURL(const TCHAR* Key, FString& OutURL, bool bCheckRocket = false);

	/** Replace {VERSION}/{I18N}/{PAGEID} wildcards in the supplied documentation URL. */
	void ReplaceDocumentationURLWildcards(FString& Url, const FCultureRef& Culture, const FString& PageId = FString());
}
