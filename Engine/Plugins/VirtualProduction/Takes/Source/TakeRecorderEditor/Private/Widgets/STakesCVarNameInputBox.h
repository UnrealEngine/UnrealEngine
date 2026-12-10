// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Geometry.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class IConsoleObject;
class ITableRow;
class SEditableTextBox;
class STableViewBase;
struct FOptionalSize;

/**
 * Text entry box that autocompletes against the registered console variables.
 *
 * Nothing is ever executed. An accepted name is reported through OnCVarNameCommitted and the widget takes no further action.
 * Only variables are offered as suggestions, since console commands carry no value worth recording.
 */
class STakesCVarNameInputBox : public SCompoundWidget
{
public:
	/** Reports a name the user accepted. Does not fire per keystroke. */
	DECLARE_DELEGATE_OneParam(FOnCVarNameCommitted, const FString& /*CVarName*/)

	/** Return false to keep ConsoleObject out of the suggestion list. */
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnFilterConsoleObject, const FString& /*CVarName*/, IConsoleObject& /*ConsoleObject*/)

	/** Return false to reject CVarName, filling OutError with the message shown beneath the box. */
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnVerifyCVarName, const FString& /*CVarName*/, FText& /*OutError*/)

	SLATE_BEGIN_ARGS(STakesCVarNameInputBox)
		: _SuggestionListPlacement(MenuPlacement_BelowAnchor)
		{}

		/** Bind to the underlying property so external edits and undo are reflected. */
		SLATE_ATTRIBUTE(FText, Text)

		/** Hint text to show in the text input widget when empty. */
		SLATE_ATTRIBUTE(FText, HintText)

		/**
		 * Console variables withheld from the suggestion list. Bind to a getter, not a snapshot, so the list
		 * tracks the current contents. Withheld names are still accepted if typed in full; rejecting them
		 * is OnVerifyCVarName's job.
		 */
		SLATE_ATTRIBUTE(TSet<FString>, ProposedCVarsFilter)

		/** Rows near the bottom of a details panel want MenuPlacement_AboveAnchor. */
		SLATE_ARGUMENT(EMenuPlacement, SuggestionListPlacement)

		SLATE_EVENT(FOnCVarNameCommitted, OnCVarNameCommitted)

		SLATE_EVENT(FOnFilterConsoleObject, OnFilterConsoleObject)

		SLATE_EVENT(FOnVerifyCVarName, OnVerifyCVarName)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	//~ Begin SWidget interface
	virtual FReply OnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnFocusReceived(const FGeometry& InGeometry, const FFocusEvent& InFocusEvent) override;
	virtual bool SupportsKeyboardFocus() const override;
	//~ End SWidget interface

private:
	void HandleTextChanged(const FText& InText);
	void HandleTextCommitted(const FText& InText, ETextCommit::Type InCommitType);
	void HandleSuggestionSelectionChanged(TSharedPtr<FString> InSuggestion, ESelectInfo::Type InSelectInfo);
	TSharedRef<ITableRow> HandleGenerateSuggestionRow(TSharedPtr<FString> InSuggestion, const TSharedRef<STableViewBase>& InOwnerTable);

	/** Rebuilds the suggestion list from the console manager and opens or closes the popup to match. */
	void RefreshSuggestions(const FString& InSearchText);

	/** Moves the highlight by InStep, wrapping at both ends. */
	void StepSelection(int32 InStep);

	/** Copies the highlighted suggestion into the text box without accepting it. */
	void PreviewSelectedSuggestion();

	void CloseSuggestions();

	/** Accepts InCVarName if it passes verification, reporting an inline error if it does not. */
	void CommitCVarName(const FString& InCVarName);

	/** Rebinds the text box to the Text attribute after PreviewSelectedSuggestion replaced it with a fixed value. */
	void RestoreBoundText();

	/** Get the max width of the list showing suggestions of CVar names. */
	FOptionalSize GetSuggestionListMaxWidth() const;

	/** Gets the help text for the CVar if found, otherwise returns an empty text. */
	FText GetTooltipText() const;

	/** Text input box for entering the CVar name. */
	TSharedPtr<SEditableTextBox> InputText;

	/** The box that holds the suggestion list. */
	TSharedPtr<SMenuAnchor> SuggestionBox;

	/** List view of all CVar name suggestions based on user input. */
	TSharedPtr<SListView<TSharedPtr<FString>>> SuggestionListView;

	/** List of all suggested CVar names that match the user input. */
	TArray<TSharedPtr<FString>> SuggestionList;

	/** Substring highlighted within each suggestion row. */
	FText SuggestionHighlight;

	/** INDEX_NONE when nothing is highlighted. */
	int32 SelectedSuggestion = INDEX_NONE;

	/** Suppresses the text and selection changed handlers while this widget drives either of them itself. */
	bool bIgnoreProgrammaticChange = false;

	/** Text supplied by the owner, rebound after a suggestion preview so the box keeps tracking it. */
	TAttribute<FText> TextAttribute;

	/** Console variables withheld from the suggestion list, re-read on every refresh. */
	TAttribute<TSet<FString>> ProposedCVarsFilter;

	FOnCVarNameCommitted OnCVarNameCommitted;
	FOnFilterConsoleObject OnFilterConsoleObject;
	FOnVerifyCVarName OnVerifyCVarName;
};
