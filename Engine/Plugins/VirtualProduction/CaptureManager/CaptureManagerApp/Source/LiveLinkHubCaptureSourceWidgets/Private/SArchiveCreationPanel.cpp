// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SArchiveCreationPanel.h"

#include "Utils.h"

#include "CaptureSourceFrameworkModule.h"

#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "DesktopPlatformModule.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubCaptureSourceWidgets_SArchiveCreationPanel"

namespace UE::CaptureManager
{

const FText SArchiveCreationPanel::BrowseToLocationText = LOCTEXT("BrowseToArhiveLocation", "Browse to archive location");
const FText SArchiveCreationPanel::CreateText = LOCTEXT("Create", "Create...");
const FText SArchiveCreationPanel::NameText = LOCTEXT("Name", "Name");

TMap<FString, FString> SArchiveCreationPanel::LastLocationByFactoryId = {};
// We protect the last location map with a mutex out of an abundance of caution
FCriticalSection SArchiveCreationPanel::LastLocationCriticalSection;

FReply SArchiveCreationPanel::CreateSource()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	check(DesktopPlatform);

	FString ArchiveFolderPath;

	const bool bIsSelected = DesktopPlatform->OpenDirectoryDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		BrowseToLocationText.ToString(),
		GetLastLocation(),
		ArchiveFolderPath
	);

	if (bIsSelected)
	{
		TMap<FString, FPropertyValue> ParamValues;
		ParamValues.Emplace(TEXT("StoragePath"), MakePropertyValue<FString>(ArchiveFolderPath));

		const FString CaptureSourceName = SourceNameEntryBox->GetText().ToString();
		SetLastLocation(ArchiveFolderPath);

		OnSourceConfigured.ExecuteIfBound(FactoryId, CaptureSourceName, ParamValues);
	}

	return FReply::Handled();
}

void SArchiveCreationPanel::OnValidityChanged()
{
	CreateButton->SetEnabled(bSourceNameIsValid);
}

bool SArchiveCreationPanel::OnSourceNameChanged(const FText& InText, FText& OutErrorMessage)
{
	bSourceNameIsValid = ValidateCaptureSourceName(InText, OutErrorMessage);
	OnValidityChanged();
	return bSourceNameIsValid;
}

// We override the default behaviour when the enter key is pressed on the source name widget, to keep the creation panel open. 
// We instead forward the user's focus onto the next widget.
FReply SArchiveCreationPanel::OnSourceNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	if (KeyEvent.GetKey() == EKeys::Enter)
	{
		return FReply::Handled().SetUserFocus(CreateButton.ToSharedRef(), EFocusCause::Navigation);
	}

	return FReply::Unhandled();
}

void SArchiveCreationPanel::Construct(const FArguments& InArgs)
{
	FactoryId = InArgs._FactoryId;
	OnSourceConfigured = InArgs._OnSourceConfigured;

	constexpr float MinDesiredWidth = 100.0f;
	constexpr float GridPanelPadding = 2.0f;

	CreateButton = SNew(SButton)
		.HAlign(EHorizontalAlignment::HAlign_Center)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.ContentPadding(FMargin(6, 2))
		.Text(CreateText)
		.OnClicked(this, &SArchiveCreationPanel::CreateSource);

	SourceNameEntryBox = SNew(SEditableTextBox)
		.MinDesiredWidth(MinDesiredWidth)
		.OnVerifyTextChanged(this, &SArchiveCreationPanel::OnSourceNameChanged)
		.OnKeyDownHandler(this, &SArchiveCreationPanel::OnSourceNameKeyDown);

	ChildSlot
		[
			SNew(SGridPanel)
				+ SGridPanel::Slot(0, 0)
				.Padding(GridPanelPadding)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
						.Text(NameText)
				]
				+ SGridPanel::Slot(1, 0)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.Padding(GridPanelPadding)
				[
					SourceNameEntryBox.ToSharedRef()
				]
				+ SGridPanel::Slot(1, 1)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.Padding(GridPanelPadding)
				[
					CreateButton.ToSharedRef()
				]
		];

	// Update the starting validity
	FText ErrorMessage;

	if (OnSourceNameChanged(SourceNameEntryBox->GetText(), ErrorMessage))
	{
		SourceNameEntryBox->SetError(ErrorMessage);
	}
}

FString SArchiveCreationPanel::GetLastLocation() const
{
	FScopeLock Lock(&LastLocationCriticalSection);

	const FString* LastLocation = LastLocationByFactoryId.Find(FactoryId);

	if (LastLocation)
	{
		return *LastLocation;
	}

	// Sensible default location
	return IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*FPaths::ProjectContentDir());
}

void SArchiveCreationPanel::SetLastLocation(const FString& Location)
{
	FScopeLock Lock(&LastLocationCriticalSection);

	if (FString* LastLocation = LastLocationByFactoryId.Find(FactoryId))
	{
		*LastLocation = Location;
	}
	else
	{
		LastLocationByFactoryId.Emplace(FactoryId, Location);
	}
}

} // UE::CaptureManager

#undef LOCTEXT_NAMESPACE