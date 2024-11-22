// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "EditorUndoClient.h"
#include "Widgets/SWidget.h"

class UWorldBookmark;
struct FWorldBookmarkCategory;

/** UI customization for UWorldBookmark */
class FWorldBookmarkDetailsCustomization : public IDetailCustomization, public FEditorUndoClient
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	FWorldBookmarkDetailsCustomization();
	~FWorldBookmarkDetailsCustomization();

protected:
	//~ Begin IDetailCustomization Interface.
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization Interface.

	/** FEditorUndoClient interface */
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	/** End FEditorUndoClient interface */

	void RefreshCustomDetail();

private:
	/** The detail builder for this cusomtomisation. */
	IDetailLayoutBuilder* CachedDetailBuilder;
};

/** UI customization for FWorldBookmarkCategory */
class FWorldBookmarkCategoryCustomization : public IPropertyTypeCustomization
{
public:
	/** Factory method to create an instance */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FWorldBookmarkCategoryCustomization();

	/** IPropertyTypeCustomization overrides */
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:
	TSharedRef<SWidget> MakeCategoryComboWidget(TSharedPtr<FWorldBookmarkCategory> InItem);

	void OnCategoryChanged(TSharedPtr<FWorldBookmarkCategory> NewSelection, ESelectInfo::Type SelectInfo);
	void AddCategory(const FWorldBookmarkCategory& InCategory);
	void SortCategories();
	bool CreateNewCategory(FWorldBookmarkCategory& OutNewCategory);

	FLinearColor GetSelectedCategoryColor() const;
	EVisibility GetSelectedCategoryColorVisibility() const;
	FText GetSelectedCategoryText() const;

	TSharedPtr<IPropertyHandle> StructPropertyHandle;

	static const FName NAME_NewCategory;
	
	TArray<TSharedPtr<FWorldBookmarkCategory>> KnownCategories;
};