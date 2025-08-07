// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Internationalization/Text.h"
#include "Misc/Paths.h"
#include "EaseCurveSerializer.generated.h"

class UEaseCurveLibrary;
class FString;
class FText;

#define UE_API EASECURVETOOL_API

/**
 * Derive from this class to make additional ease curve serializers capable of custom
 * saving and loading of presets.
 */
UCLASS(MinimalAPI, Abstract)
class UEaseCurveSerializer : public UObject
{
	GENERATED_BODY()

public:
	static bool PromptUserForFilePath(FString& OutFilePath, const bool bInImport)
	{
		IDesktopPlatform* const DesktopPlatform = FDesktopPlatformModule::Get();
		if (!DesktopPlatform)
		{
			return false;
		}

		const void* const ParentWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
		const FString Title = TEXT("Select File Location");
		const FString FileTypes = TEXT("All Files (*.*)|*.*");

		bool bSuccess;
		TArray<FString> OutFilePaths;

		if (bInImport)
		{
			bSuccess = DesktopPlatform->OpenFileDialog(ParentWindowHandle
				, Title
				, FPaths::GetPath(OutFilePath)
				, FPaths::GetBaseFilename(OutFilePath)
				, FileTypes
				, EFileDialogFlags::None
				, OutFilePaths);
		}
		else
		{
			bSuccess = DesktopPlatform->SaveFileDialog(ParentWindowHandle
				, Title
				, FPaths::GetPath(OutFilePath)
				, FPaths::GetBaseFilename(OutFilePath)
				, FileTypes
				, EFileDialogFlags::None
				, OutFilePaths);
		}

		if (!bSuccess || OutFilePaths.Num() != 1)
		{
			return false;
		}

		OutFilePath = OutFilePaths[0];

		return true;
	}

	/** The display name text to show for menu entries */
	UE_API virtual FText GetDisplayName() const
	{
		return FText::GetEmpty();
	}

	/** The display tooltip text to show for menu entries */
	UE_API virtual FText GetDisplayTooltip() const
	{
		return FText::GetEmpty();
	}

	/**
	 * Exports an Ease Curve Library asset to an external file.
	 * Override to implement custom export logic (for a specific file type for example)
	 *
	 * @param InFilePath The path to the file where the library will be exported
	 * @param InLibraries The Ease Curve Library assets to export
	 *
	 * @return True if the export operation was successful, false otherwise
	 */
	UE_API virtual bool Export(const FString& InFilePath, TSet<UEaseCurveLibrary*> InLibraries)
	{
		return false;
	}

	/**
	 * Imports an Ease Curve Library asset from an external file.
	 * Override to implement custom import logic (for a specific file type for example)
	 *
	 * @param InFilePath The path to the file where the library will be exported
	 * @param InLibraries The Ease Curve Library assets to import
	 *
	 * @return True if the import operation was successful, false otherwise
	 */
    UE_API virtual bool Import(const FString& InFilePath, TSet<UEaseCurveLibrary*> InLibraries)
	{
		return false;
	}
};

#undef UE_API
