// Copyright Epic Games, Inc. All Rights Reserved.

#include "STmvMediaDirectoryPicker.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "STmvMediaDirectoryPicker"

void STmvMediaDirectoryPicker::Construct( const FArguments& InArgs )
{
	BrowseTitle = InArgs._BrowseTitle;
	BrowseDirectory = InArgs._BrowseDirectory;
	DirectoryPath = InArgs._DirectoryPath;
	OnDirectoryChanged = InArgs._OnDirectoryChanged;
	
	TSharedPtr<SButton> OpenButton;
	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SAssignNew(DirectoryTextBox, SEditableTextBox)
			.Text(this, &STmvMediaDirectoryPicker::GetDirectoryTextBoxText)
			.Font(InArgs._Font)
			.SelectAllTextWhenFocused(true)
			.ClearKeyboardFocusOnCommit(false)
			.OnTextCommitted(this, &STmvMediaDirectoryPicker::OnDirectoryTextCommited)
			.SelectAllTextOnCommit(false)
			.IsReadOnly(InArgs._IsReadOnly)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		.VAlign(VAlign_Center)
		[
			SAssignNew(OpenButton, SButton)
			.ButtonStyle(InArgs._BrowseButtonStyle)
			.ToolTipText(InArgs._BrowseButtonToolTip)
			.OnClicked(this, &STmvMediaDirectoryPicker::OnBrowseButtonClicked)
			.ContentPadding(2.0f)
			.ForegroundColor(FSlateColor::UseForeground())
			.IsFocusable(false)
			[
				SNew(SImage)
				.Image(InArgs._BrowseButtonImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
	];

	OpenButton->SetEnabled(InArgs._IsEnabled);
}

void STmvMediaDirectoryPicker::OnDirectoryTextCommited(const FText& InText, ETextCommit::Type InCommitType)
{
	OnDirectoryChanged.ExecuteIfBound(InText.ToString());
}

FText STmvMediaDirectoryPicker::GetDirectoryTextBoxText() const
{
	return FText::FromString(DirectoryPath.Get());
}

FReply STmvMediaDirectoryPicker::OnBrowseButtonClicked()
{
	const FString DefaultPath = BrowseDirectory.IsSet() ? BrowseDirectory.Get() : DirectoryPath.Get();
	FString OutDirectory;

	if ( OpenPlatformDirectoryPicker(OutDirectory, DefaultPath) )
	{
		OnDirectoryChanged.ExecuteIfBound(OutDirectory);
	}

	return FReply::Handled();
}

bool STmvMediaDirectoryPicker::OpenPlatformDirectoryPicker(FString& OutDirectory, const FString& InDefaultPath) const
{
	bool bFolderSelected = false;
	if ( IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get() )
	{
		TSharedPtr<SWindow> ParentWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
		void* ParentWindowHandle = (ParentWindow.IsValid() && ParentWindow->GetNativeWindow().IsValid())
			? ParentWindow->GetNativeWindow()->GetOSWindowHandle()
			: nullptr;

		FString OutFolderName;
		bFolderSelected = DesktopPlatform->OpenDirectoryDialog(
			ParentWindowHandle,
			BrowseTitle.Get().ToString(),
			InDefaultPath,
			OutFolderName
		);

		if ( bFolderSelected )
		{
			OutDirectory = OutFolderName;
		}
	}

	return bFolderSelected;
}

#undef LOCTEXT_NAMESPACE
