// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Types/SlateEnums.h"
#include "Widgets/Input/SComboBox.h"
#include "PropertyCustomizationHelpers.h"

class IPropertyHandle;
class SSearchBox;
class SSuggestionTextBox;

/** Details customization for arrays composed of FName properties (or wrappers). The array contents are selected from a predetermined source list.*/
class SNiagaraNamePropertySelector : public SCompoundWidget 
{
public:
	SLATE_BEGIN_ARGS(SNiagaraNamePropertySelector)
		: _AllowTypedNames(false)
	{ }
		/** Whether to edit the name in a text box with suggestions, so names that aren't in the options can be set */
		SLATE_ARGUMENT(bool, AllowTypedNames)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, TSharedRef<IPropertyHandle> InBaseProperty, const TArray<TSharedPtr<FName>>& InOptionsSource);
	
	void SetSourceArray(TArray<TSharedPtr<FName>>& InOptionsSource);

	virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private: 
	void OnComboOpening();
	
	void OnSelectionChanged(TSharedPtr<FName> InNewSelection, ESelectInfo::Type);
	
	TSharedRef<SWidget> MakeSelectionWidget(TSharedPtr<FName> InItem);
	
	FText GetComboText() const;
	
	void OnSearchBoxTextChanged(const FText& InSearchText);

	void OnSearchBoxTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);

	void OnShowingSuggestions(const FString& InText, TArray<FString>& OutSuggestions);

	void OnTypedNameCommitted(const FText& NewText, ETextCommit::Type CommitInfo);

	FText GetTypedNameText() const;

	TSharedRef<ITableRow> GenerateAddElementRow(TSharedPtr<FName> Entry, const TSharedRef<STableViewBase> &OwnerTable) const;

	void GenerateFilteredElementList(const FString& InSearchText);
	
	FText GetCurrentSearchString() const { return CurrentSearchString; };

private:
	TArray<TSharedPtr<FName>> OptionsSourceList;
	/** List of component class names, filtered by the current search string */
	TArray<TSharedPtr<FName>> FilteredSourceList;
	/** The current array property being edited */
	TSharedPtr<IPropertyHandle> PropertyHandle;

	/** The search box control - part of the combo drop down */
	TSharedPtr<SSearchBox> SearchBox;

	/** The component list control - part of the combo drop down */
	TSharedPtr< SListView<TSharedPtr<FName>> > ElementsListView;
	
	/** The current search string */
	FText CurrentSearchString;

	TSharedPtr<SComboButton> ElementButton;

	TSharedPtr<SSuggestionTextBox> TypedNameBox;

	bool bAllowTypedNames = false;
};
