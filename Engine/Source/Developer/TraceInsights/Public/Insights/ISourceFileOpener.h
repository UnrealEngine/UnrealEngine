// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

namespace UE::Insights
{

/** Modular feature name of ISourceFileOpener implementations. */
extern TRACEINSIGHTS_API const FName SourceFileOpenerFeatureName;

/**
 * Opens source files recorded in traces that the source code accessor can't, such as Verse files whose traced path is
 * relative to their package. Insights uses the first registered opener that accepts a file. When that opener finds no local
 * file, Insights looks for the traced path under its source files search path and opens the match with the same opener.
 * Implementations register with IModularFeatures under SourceFileOpenerFeatureName and must unregister before they are
 * destroyed.
 */
class ISourceFileOpener : public IModularFeature
{
public:
	virtual ~ISourceFileOpener() = default;

	/** Whether this opener handles a source file as the trace recorded it, for example by its extension. */
	virtual bool CanOpen(FStringView TracedFile) const = 0;

	/** The existing local files the traced path can refer to, best first. Empty when none exists. */
	virtual TArray<FString> FindLocalFiles(FStringView TracedFile) const = 0;

	/** Name of the application files open in, as in "Open Source in Visual Studio Code". */
	virtual FText GetEditorName() const = 0;

	/**
	 * Opens a local file: one FindLocalFiles returned, or the match Insights found under its source files search path.
	 * @param Line 1-based line to show; 0 for none.
	 * @return False if the file could not be opened.
	 */
	virtual bool OpenFileAtLine(const FString& LocalFile, uint32 Line) const = 0;
};

/**
 * The existing files RelativeFile names under each of RootDirs, in RootDirs order and without duplicates. A path that
 * leads out of a root matches nothing under it. An absolute RelativeFile is returned alone, if it exists.
 */
TRACEINSIGHTS_API TArray<FString> FindRelativeSourceFiles(FStringView RelativeFile, TConstArrayView<FString> RootDirs);

} // namespace UE::Insights
