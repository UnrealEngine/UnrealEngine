// Copyright Epic Games, Inc. All Rights Reserved.

#include "TmvMediaFilePathCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "Input/DragAndDrop.h"
#include "Misc/Paths.h"
#include "SDropTarget.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SFilePathPicker.h"

#define LOCTEXT_NAMESPACE "FTmvMediaFilePathCustomization"

/* IPropertyTypeCustomization interface
 *****************************************************************************/

TSharedRef<IPropertyTypeCustomization> FTmvMediaFilePathCustomization::MakeInstance()
{
	return MakeShared<FTmvMediaFilePathCustomization>();
}

void FTmvMediaFilePathCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle,
	FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
}

void FTmvMediaFilePathCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle,
	IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PathStringProperty = InPropertyHandle->GetChildHandle("FilePath");
	
	// Set filter.
	FString FileTypeFilter = TEXT("All files (*.*)|*.*");

	// Add file picker.
	InChildBuilder.AddCustomRow(LOCTEXT("FilePathLabel", "Filepath"))
		.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(0.0f)
		.MinDesiredWidth(125.0f)
		[
			SNew(SDropTarget)	// Support drag and drop of external files.
			.OnAllowDrop(this, &FTmvMediaFilePathCustomization::HandleVerifyDrag)
			.OnDropped(this, &FTmvMediaFilePathCustomization::HandleDropEvent)
			[
				SNew(SFilePathPicker)
				.BrowseButtonImage(FAppStyle::GetBrush("PropertyWindow.Button_Ellipsis"))
				.BrowseButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.BrowseButtonToolTip(LOCTEXT("FileButtonToolTipText", "Choose a file from this computer"))
				.BrowseDirectory_Lambda([this]()->FString
				{
					return FPaths::GetPath(HandleFilePathPickerFilePath());
				})
				.BrowseTitle(LOCTEXT("PropertyEditorTitle", "File picker..."))
				.FilePath(this, &FTmvMediaFilePathCustomization::HandleFilePathPickerFilePath)
				.FileTypeFilter(FileTypeFilter)
				.OnPathPicked(this, &FTmvMediaFilePathCustomization::HandleFilePathPickerPathPicked)
			]
		];
}

FString FTmvMediaFilePathCustomization::HandleFilePathPickerFilePath() const
{
	FString FilePath;
	if (PathStringProperty)
	{
		PathStringProperty->GetValue(FilePath);
	}
	return FilePath;
}

void FTmvMediaFilePathCustomization::HandleFilePathPickerPathPicked(const FString& InPickedPath)
{
	if (!PathStringProperty)
	{
		return;
	}

	// The picker usually returns a path relative to executable. Absolute path is preferable.
	FString ConfigFilepath = FPaths::ConvertRelativePathToFull(InPickedPath);

	// Check if the path is under the current project
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());

	if (FPaths::IsUnderDirectory(ConfigFilepath, ProjectDir))
	{
		// If so, make it relative to that.
		FPaths::MakePathRelativeTo(ConfigFilepath, *ProjectDir);
	}

	PathStringProperty->SetValue(ConfigFilepath);
}

bool FTmvMediaFilePathCustomization::HandleVerifyDrag(TSharedPtr<FDragDropOperation> InDragOperation)
{
	if (InDragOperation && InDragOperation->IsOfType<FExternalDragOperation>())
	{
		TSharedPtr<FExternalDragOperation> ExternalDragOperation = StaticCastSharedPtr<FExternalDragOperation>(InDragOperation);
		return ExternalDragOperation && ExternalDragOperation->HasFiles();
	}
	return false;
}

FReply FTmvMediaFilePathCustomization::HandleDropEvent(const FGeometry& InGeometry, const FDragDropEvent& InDropEvent)
{
	const TSharedPtr<FDragDropOperation> DropOperation = InDropEvent.GetOperation();
	if (DropOperation && DropOperation->IsOfType<FExternalDragOperation>())
	{
		TSharedPtr<FExternalDragOperation> ExternalDragOperation = StaticCastSharedPtr<FExternalDragOperation>(DropOperation);
		if (ExternalDragOperation->HasFiles())
		{
			HandleFilePathPickerPathPicked(ExternalDragOperation->GetFiles()[0]);
			return FReply::Handled();
		}
	}
	return FReply::Unhandled();
}
#undef LOCTEXT_NAMESPACE
