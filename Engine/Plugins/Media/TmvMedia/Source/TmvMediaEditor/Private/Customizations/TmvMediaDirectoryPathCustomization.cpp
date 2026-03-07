// Copyright Epic Games, Inc. All Rights Reserved.

#include "TmvMediaDirectoryPathCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "Input/DragAndDrop.h"
#include "SDropTarget.h"
#include "Styling/AppStyle.h"
#include "Utils/TmvMediaPathUtils.h"
#include "Widgets/STmvMediaDirectoryPicker.h"
#include "Widgets/TmvMediaEditorTranscodeUtils.h"

#define LOCTEXT_NAMESPACE "FTmvMediaDirectoryPathCustomization"

/* IPropertyTypeCustomization interface
 *****************************************************************************/

TSharedRef<IPropertyTypeCustomization> FTmvMediaDirectoryPathCustomization::MakeInstance()
{
	return MakeShared<FTmvMediaDirectoryPathCustomization>();
}

void FTmvMediaDirectoryPathCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle,
	FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
}

void FTmvMediaDirectoryPathCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle,
	IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PathStringProperty = InPropertyHandle->GetChildHandle("Path");
	
	// Add Directory picker.
	InChildBuilder.AddCustomRow(LOCTEXT("DirectoryPathLabel", "Path"))
		.NameContent()
		[
			InPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(0.0f)
		.MinDesiredWidth(125.0f)
		[
			SNew(SDropTarget)	// Support drag and drop of external files.
			.OnAllowDrop(this, &FTmvMediaDirectoryPathCustomization::HandleVerifyDrag)
			.OnDropped(this, &FTmvMediaDirectoryPathCustomization::HandleDropEvent)
			[
				SNew(STmvMediaDirectoryPicker)
				.BrowseButtonImage(FAppStyle::GetBrush("PropertyWindow.Button_Ellipsis"))
				.BrowseButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.BrowseButtonToolTip(LOCTEXT("DirectoryButtonToolTipText", "Choose a directory from this computer"))
				.BrowseDirectory_Lambda([this]() -> FString
				{
					const FString DirectoryPath = GetDirectoryPath(/*bReturnEmptyOnMultiSelect*/ true);
					return !DirectoryPath.IsEmpty() ?
						UE::TmvMedia::PathUtils::ConvertSanitizedPathToFull(DirectoryPath) : FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
				})
				.BrowseTitle(LOCTEXT("BrowseTitle", "Directory picker..."))
				.DirectoryPath(this, &FTmvMediaDirectoryPathCustomization::GetDirectoryPath, /*bReturnEmptyOnMultiSelect*/ false)
				.OnDirectoryChanged(this, &FTmvMediaDirectoryPathCustomization::HandleDirectoryPickerDirectoryChanged)
			]
		];
}

FString FTmvMediaDirectoryPathCustomization::GetDirectoryPath(bool bReturnEmptyOnMultiSelect) const
{
	FString FilePath;
	if (PathStringProperty)
	{
		if (PathStringProperty->GetValue(FilePath) == FPropertyAccess::Result::MultipleValues)
		{
			return !bReturnEmptyOnMultiSelect ? NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values").ToString() : FString();
		}
	}
	return FilePath;
}

void FTmvMediaDirectoryPathCustomization::HandleDirectoryPickerDirectoryChanged(const FString& InPickedDirectory)
{
	if (PathStringProperty)
	{
		PathStringProperty->SetValue(UE::TmvMedia::PathUtils::GetSanitizedPath(InPickedDirectory));
	}
}

bool FTmvMediaDirectoryPathCustomization::HandleVerifyDrag(TSharedPtr<FDragDropOperation> InDragOperation)
{
	if (InDragOperation && InDragOperation->IsOfType<FExternalDragOperation>())
	{
		TSharedPtr<FExternalDragOperation> ExternalDragOperation = StaticCastSharedPtr<FExternalDragOperation>(InDragOperation);
		return ExternalDragOperation && ExternalDragOperation->HasFiles();
	}
	return false;
}

FReply FTmvMediaDirectoryPathCustomization::HandleDropEvent(const FGeometry& InGeometry, const FDragDropEvent& InDropEvent)
{
	const TSharedPtr<FDragDropOperation> DropOperation = InDropEvent.GetOperation();
	if (DropOperation && DropOperation->IsOfType<FExternalDragOperation>())
	{
		TSharedPtr<FExternalDragOperation> ExternalDragOperation = StaticCastSharedPtr<FExternalDragOperation>(DropOperation);
		if (ExternalDragOperation->HasFiles())
		{
			const FString SanitizedPath = UE::TmvMedia::PathUtils::GetSanitizedPath(ExternalDragOperation->GetFiles()[0]);
			HandleDirectoryPickerDirectoryChanged(UE::TmvMedia::PathUtils::GetDirectoryFullPath(SanitizedPath));
			return FReply::Handled();
		}
	}
	return FReply::Unhandled();
}
#undef LOCTEXT_NAMESPACE
