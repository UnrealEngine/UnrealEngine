// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabSaveDialog.h"

#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"

namespace UE::Interchange::Exporter
{
	bool PromptForSavePath(FString& OutFilePath, const FText& DialogTitle, const FString& FileTypeFilter,
	                       const FString& DefaultExtension)
	{
		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		if (DesktopPlatform == nullptr)
		{
			return false;
		}

		FString DefaultPath = FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_EXPORT);
		TArray<FString> OutFilenames;
		const bool bFileChosen = DesktopPlatform->SaveFileDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
			DialogTitle.ToString(),
			DefaultPath,
			FString(),
			FileTypeFilter,
			EFileDialogFlags::None,
			OutFilenames);

		if (!bFileChosen || OutFilenames.IsEmpty())
		{
			return false;
		}

		OutFilePath = OutFilenames[0];

		if (FPaths::GetExtension(OutFilePath, /*bIncludeDot=*/false).Compare(DefaultExtension, ESearchCase::IgnoreCase) != 0)
		{
			OutFilePath = FPaths::ChangeExtension(OutFilePath, DefaultExtension);
		}

		FEditorDirectories::Get().SetLastDirectory(ELastDirectory::GENERIC_EXPORT, FPaths::GetPath(OutFilePath));
		return true;
	}

} // namespace UE::Interchange::Exporter
