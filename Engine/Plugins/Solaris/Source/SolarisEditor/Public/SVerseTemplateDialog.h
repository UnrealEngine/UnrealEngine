// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"

class SWindow;
class ITableRow;
class STableViewBase;
class SBox;
class SEditableTextBox;
template<typename ItemType> class SListView;
struct FVerseTemplateItem;

struct FVerseTemplateDialogOptions
{
	/** Only show component templates */
	bool bComponentsOnly = false;

	/** Whether to allow creating an empty verse file (i.e. not selecting a template) */
	bool bAllowCreateEmpty = true;
};

struct FVerseTemplateDialogOutput
{
	/** Suggested verse file basename (no path, no extension) which can be empty */
	FString BaseFilename;

	/** Verse file content which can be empty */
	FString FileContent;
};

class SVerseTemplateDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseTemplateDialog)
	{}
	SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	SLATE_ARGUMENT(FVerseTemplateDialogOptions, Options)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** 
	 * Shows a verse template dialog
	 * @param Title Dialog title
	 * @param Options See FVerseTemplateDialogOptions
	 * @param Output See FVerseTemplateDialogOutput
	 * @return false if the dialog was closed with the intent of canceling the verse creation process
	 */
	SOLARISEDITOR_API static bool Show(const FText& Title, const FVerseTemplateDialogOptions& Options, FVerseTemplateDialogOutput& Output);

private:
	void GenerateTemplateItems(bool bComponentsOnly);

	/** Creates a row in the template list */
	TSharedRef<ITableRow> MakeTemplateItemRow(TSharedPtr<FVerseTemplateItem> TemplateItem, const TSharedRef<STableViewBase>& OwnerTable);

	/** Handler for when a template is selected in the list */
	void OnTemplateSelected(TSharedPtr<FVerseTemplateItem> TemplateItem, ESelectInfo::Type SelectInfo);

	void SetupTemplateContent();
	void BuildConfigUI();

	void OnReplacementChanged(int32 ReplacementIdx, const FString& Value);
	void OnReplacementCommitted(int32 ReplacementIdx, const FString& Value);

	void ApplyReplacements();

	void AllocateReplacementGuids(int32 Size);

	FText GetPreviewContent() const;

	FReply OnCreate();
	FReply OnCreateEmpty();
	FReply OnCancelClicked();

private:
	TWeakPtr<SWindow> ParentWindow;

	TSharedPtr< SListView< TSharedPtr<FVerseTemplateItem> > > TemplateListView;
	TArray< TSharedPtr<FVerseTemplateItem> > TemplateItems;

	FTextBlockStyle Header1;
	FTextBlockStyle Header2;

	FEditableTextBoxStyle PreviewText;

	TSharedPtr<SBox> ConfigurationBox;

	TArray<TSharedPtr<SEditableTextBox>> ReplacementTextBoxes;

	TSharedPtr<FVerseTemplateItem> CurrentTemplateItem;

	FString TemplateOriginalContent;
	FString TemplateEditedContent;

	TArray<FString> ReplacementGuids;

	/** Whether the dialog was closed with the intent of canceling the verse creation process */
	bool bCanceled = true;

	/** Whether the user decided to create an empty verse file instead of copying a template */
	bool bCreateEmpty = false;
};