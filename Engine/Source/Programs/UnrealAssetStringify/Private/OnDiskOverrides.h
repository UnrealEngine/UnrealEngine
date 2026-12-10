// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"

namespace UE::AssetStringify
{
	// Top-level key the on-disk overrides block is injected under.
	extern const TCHAR* const OnDiskOverridesKey;

	// Decodes the overridable-serialization records (override operations on property tags and the
	// sub-arrays of overridable-logic object arrays) from the package file at PackageFilename without
	// loading it, so it also shows records the loader would drop. Emits pretty-printed JSON indented to
	// sit one level inside a document's outer braces. LongPackageName roots the paths of export references.
	// Returns an empty string when the file cannot be opened or is not a package file. Any other failure
	// yields a valid block with a Diagnostics entry.
	FUtf8String BuildOnDiskOverridesJson(const FString& LongPackageName, const FString& PackageFilename);

	// Adds BlockJson to the end of the top-level object in InOutDocumentJson as a field named
	// FieldName. Splices the text rather than reparsing the document, so every byte of the existing
	// output is kept. Returns false, leaving the document untouched, when BlockJson is empty or the
	// document has no closing brace.
	bool InjectTopLevelJsonBlock(FUtf8String& InOutDocumentJson, const TCHAR* FieldName, const FUtf8String& BlockJson);
}
