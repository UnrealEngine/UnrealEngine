// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Overridden to show an edit button to launch the tag editor */
	virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> StructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	
	/** Overridden to do nothing */
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, class IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override {}

private:

	/** Callback invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
	void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

	/** Updates the selected tag*/
	void OnPropertyValueChanged();

	void BuildTagHolders();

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
