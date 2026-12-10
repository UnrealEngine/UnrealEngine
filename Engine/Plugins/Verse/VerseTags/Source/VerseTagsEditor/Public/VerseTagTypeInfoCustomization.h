// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "VerseTagTypeInfo.h"
#include "Widgets/SWidget.h"
#include "IPropertyTypeCustomization.h"

class IPropertyHandle;
struct FVerseTagTypeInfoContainer;
struct FVerseTagNode;
namespace UE::VerseTagsEditorUIUtil
{
	class IVerseTagHolder;
	class SVerseTagEditWidget;
}

class FVerseTagTypeInfoCustomization : public IPropertyTypeCustomization
{
public:

	FVerseTagTypeInfoCustomization() = default;
	~FVerseTagTypeInfoCustomization();

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/** A holder for the FVerseTagTypeInfo of each object the handle edits */
	static VERSETAGSEDITOR_API TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> MakeTagHolders(const TSharedPtr<IPropertyHandle>& StructPropertyHandle);

	/** Overridden to show an edit button to launch the tag editor */
	virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> StructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	
	/** Overridden to do nothing */
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, class IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override {}

private:

	/** Callback invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
	void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

	/** Updates the selected tag*/
	void OnPropertyValueChanged();

	/** Rebuilds the cached holders and the selected tag from the current property values */
	void RefreshTagHolders();

	/** Copy and Paste in the property's context menu */
	void CopyTags();
	void PasteTags();
	bool CanPasteTags() const;

	/** Callback function to create content for the combo button. */
	TSharedRef<SWidget> GetListContent();

	void OnTagListMenuOpenStateChanged(bool bIsOpened);

	/** Returns Tag name currently selected*/
	FText GetSelectedTagText() const;
	FText GetSelectedTagToolTipText() const;

	/** Cached property handle */
	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	/** Tag Container used for the TagWidget. */
	TSharedPtr<FVerseTagTypeInfoContainer> TagContainer;

	TArray<TSharedPtr<UE::VerseTagsEditorUIUtil::IVerseTagHolder>> TagHolders;

	FVerseTagTypeInfo SelectedTag;

	TSharedPtr<class SComboButton> EditButton;

	TWeakPtr<UE::VerseTagsEditorUIUtil::SVerseTagEditWidget> LastTagWidget;
};
