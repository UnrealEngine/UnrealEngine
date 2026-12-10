// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Framework/Text/TextLayout.h"
#include "Misc/Optional.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SCompoundWidget.h"

class FMaterialCodeLineNumbersMarshaller;
class ITableRow;
class SMenuAnchor;
class STableViewBase;
template <typename ItemType> class SListView;
struct FUMSLCompletion;
class SMaterialCodeLineNumbers;
class SMultiLineEditableText;
class SScrollBar;
class UMaterial;
class UMaterialExpressionUMSL;

/**
 * Edits the code of a UMSL expression in a large text editor, which a tab of the material editor shows next to the graph
 * when the user double-clicks the node (see UE::MaterialUMSLCodeTabs). A gutter numbers the lines, in red those of the compile errors of the expression, which are listed below the
 * code. The code the user edits is pending until it is applied to the expression, as one undoable edit that compiles the
 * material, like an edit of the graph: once the user stops typing for a second (see ApplyDelaySeconds), when the text box
 * loses focus, on Ctrl+Enter, before the shortcut saving the asset, e.g. Ctrl+S, or by ApplyPendingCode. The view never applies it by itself when it is destroyed: its tab applies or discards it before. Keys work as in code editors: Tab and Shift+Tab indent
 * and unindent, Enter keeps the indentation, a '}' typed first on its line unindents it, Ctrl+/ toggles line comments,
 * and Ctrl+F, F3 and Shift+F3 find text.
 * While typing a name, a popup lists the names that complete it, with the declaration of the selected
 * one: Up and Down select, Tab and Enter insert, Esc closes, and Ctrl+Space opens it.
 */
class SMaterialUMSLCodeView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialUMSLCodeView)
	{}
		/** Material compiling the expression, whose errors of the expression are shown. */
		SLATE_ATTRIBUTE(UMaterial*, Material)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMaterialExpressionUMSL* InExpression);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Applies the pending code, if any. */
	void ApplyPendingCode();

	/** Drops the pending code, if any, and shows the code of the expression again. */
	void DiscardPendingCode();

	/** Focuses the code with the cursor at Line and Column, from 1, e.g. those of a compile error. */
	void GoToLocation(int32 Line, int32 Column);

private:
	/** The numbers of the lines of the code, one per line: "1\n2\n...". */
	FText GetLineNumbers() const;

	FText GetCode() const;

	/**
	 * Shows the code of the expression when it was edited elsewhere, e.g. by a script, while the text box has the focus
	 * and so doesn't follow it. Pending code stays: it is the newer edit.
	 */
	void FollowExpressionCode();

	/** Gathers the compile errors of the expression and marks their lines in the gutter, when they changed. */
	void UpdateErrors();
	FText GetErrors() const;

	void OnCodeChanged(const FText& NewCode);
	void OnCodeCommitted(const FText& NewCode, ETextCommit::Type CommitType);

	FReply OnCodeKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);
	FReply OnFindKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);

	/** Breaks the line at the cursor, indenting the new line like the broken one, and once more after a '{'. */
	void InsertLineBreak();

	/** Types a '}' unindented once when only the indentation precedes the cursor on its line, else returns false. */
	bool TypeUnindentedClosingBrace();

	/** Replaces each line of the selection, or the line of the cursor, by EditLine of it, as a single undoable edit. */
	void EditSelectedLines(TFunctionRef<FString(const FString& Line)> EditLine);

	/** First and last lines of the selection, or the line of the cursor. */
	void GetSelectedLines(int32& OutFirstLine, int32& OutLastLine) const;

	/** Lines of the edited code, without their line breaks, indexed like the text box indexes them. */
	TArray<FString> GetLines() const;

	void OpenFind();
	void CloseFind();
	void FindNext(bool bReverse);
	TOptional<SSearchBox::FSearchResultData> GetFindResults() const;

	/**
	 * Lists the names that complete the one before the cursor, or closes the popup if there are none. Without a typed
	 * name, the popup only opens after "::", or when bForce is set (Ctrl+Space).
	 */
	void UpdateCompletions(bool bForce = false);
	void CloseCompletions();

	/** Replaces the name being typed by the selected completion. */
	void AcceptCompletion();

	/** Moves the selection of the popup by Delta rows. */
	void SelectCompletion(int32 Delta);

	/** The popup, below the cursor line, with the matching names on top and the selected one's declaration below. */
	TSharedRef<SWidget> MakeCompletionsPopup();
	TSharedRef<ITableRow> MakeCompletionRow(TSharedPtr<FUMSLCompletion> Completion, const TSharedRef<STableViewBase>& OwnerTable);
	FText GetSelectedDeclaration() const;

	TSharedPtr<SMultiLineEditableText> CodeText;

	/** The gutter of the line numbers, which scrolls with the code (see Tick), and the scroll bar of the code. */
	TSharedPtr<SMaterialCodeLineNumbers> LineNumbersText;
	TSharedPtr<FMaterialCodeLineNumbersMarshaller> LineNumbersMarshaller;
	TSharedPtr<SScrollBar> CodeVScrollBar;
	TSharedPtr<SScrollBar> CodeHScrollBar;
	FTextBlockStyle CodeStyle;
	FTextBlockStyle LineNumbersStyle;

	/** The line numbers, made again when the number of lines changes. */
	mutable int32 NumLineNumbers = 0;
	mutable FText LineNumbers;
	TSharedPtr<SSearchBox> FindBox;
	bool bFindVisible = false;

	TWeakObjectPtr<UMaterialExpressionUMSL> Expression;
	TAttribute<UMaterial*> Material;

	/** The compile errors of the expression, one per line. */
	FText Errors;

	/** The code the user edited, with '\n' line breaks, until it is applied or discarded. Unset when it is the code of the expression. */
	TOptional<FString> PendingCode;

	/** When the code was last edited, in FPlatformTime::Seconds: the pending code applies once the user stops typing (see Tick). */
	double LastEditTime = 0.0;

	/** How long the user stops typing for before the pending code applies. */
	static constexpr double ApplyDelaySeconds = 1.0;

	/** The code of the expression when last looked at (see FollowExpressionCode). */
	FString ExpressionCode;

	/** The popup of completions, anchored at CompletionsPadding over the code. */
	TSharedPtr<SMenuAnchor> CompletionsAnchor;
	TSharedPtr<SListView<TSharedPtr<FUMSLCompletion>>> CompletionsList;
	TArray<TSharedPtr<FUMSLCompletion>> Completions;
	FMargin CompletionsPadding;

	/** Where GoToLocation puts the cursor, on the next tick: a view just opened doesn't have its text yet. */
	TOptional<FTextLocation> PendingCursorLocation;

	/** Where the name being completed starts. */
	FTextLocation CompletionStart;

	/** Set when a key changes the name being typed, so that the change of the text it makes updates the completions. */
	bool bUpdateCompletionsOnChange = false;
};
