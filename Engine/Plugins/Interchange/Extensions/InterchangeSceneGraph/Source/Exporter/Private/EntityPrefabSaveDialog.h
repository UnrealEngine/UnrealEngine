// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

namespace UE::Interchange::Exporter
{
	/**
	 * Show a standard save-file dialog for exporting an entity. Format-agnostic: the caller supplies
	 * the dialog title, the SaveFileDialog file-type filter (e.g. "FBX File (*.fbx)|*.fbx"), and the
	 * extension to enforce (e.g. "fbx"). On success OutFilePath is populated and guaranteed to end in
	 * DefaultExtension (the filter alone would otherwise let the user pick a mismatched extension, which
	 * would silently break UExporter dispatch). The picked directory is written back to
	 * FEditorDirectories::GENERIC_EXPORT for the next prompt.
	 */
	bool PromptForSavePath(FString& OutFilePath, const FText& DialogTitle, const FString& FileTypeFilter,
	                       const FString& DefaultExtension);
}
