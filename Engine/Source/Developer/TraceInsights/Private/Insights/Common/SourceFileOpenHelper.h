// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

class FMenuBuilder;
class FUICommandInfo;

namespace UE::Insights
{

class ISourceFileOpener;

enum class ESourceFileOpenResult : uint8
{
	Opened,
	/** No local file matches the traced path. */
	NoLocalFile,
	/** Several local files match; the Open Source submenu lists them. */
	Ambiguous,
	/** The opener could not open the single match. */
	OpenFailed,
};

ISourceFileOpener* FindSourceFileOpener(TConstArrayView<ISourceFileOpener*> Openers, FStringView TracedFile);

/** The first registered ISourceFileOpener that accepts TracedFile, or null when the source code accessor opens it. */
ISourceFileOpener* FindSourceFileOpener(FStringView TracedFile);

/** Opens TracedFile with Opener when exactly one of the opener's own local files matches it. */
ESourceFileOpenResult OpenWithSourceFileOpener(const ISourceFileOpener& Opener, FStringView TracedFile, uint32 Line);

/**
 * Whether OpenSourceFile can try TracedFile: the opener that handles it has a local file for it, or no opener handles it
 * and the source code accessor is available.
 */
bool CanOpenSourceFile(const FString& TracedFile);

/**
 * Opens a source location recorded in the trace, through the opener that handles it, else through the source code
 * accessor. An opener opens its own single local match or, when it has none, the file the source files search path gives
 * the traced path. Failures are reported through ISourceCodeAccessModule::OnOpenFileFailed.
 */
void OpenSourceFile(const FString& TracedFile, uint32 Line);

/**
 * Adds the Open Source entry for the selected timer's source location to a context menu. A file an opener handles gets
 * an entry that opens its single local match, or a submenu of the matches when there are several; when the opener has
 * none, the file the source files search path gives is its match. Other files get OpenSourceCommand, labelled for the
 * source code accessor.
 */
void AddOpenSourceMenuEntry(FMenuBuilder& MenuBuilder, TSharedPtr<const FUICommandInfo> OpenSourceCommand, bool bHasSourceLocation, const FString& TracedFile, uint32 Line);

} // namespace UE::Insights
