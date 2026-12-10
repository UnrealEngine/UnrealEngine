// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMaterialUMSLCodeView.h"

#include "Materials/Material.h"
#include "MaterialUMSLCodeHighlighter.h"
#include "MaterialUMSLEditingLibrary.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Materials/UMSLCompiler.h"
#include "Misc/StringBuilder.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "Styling/AppStyle.h"
#include "Text/HLSLSyntaxHighlighterMarshaller.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Text/BaseTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextRun.h"
#include "Framework/Text/TextLayout.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SMaterialUMSLCodeView"

using UE::MaterialEditor::NormalizeCodeLineBreaks;

// Lays out the line numbers of the gutter, a run per line, the lines with an error in the error color (see SetErrorLines).
class FMaterialCodeLineNumbersMarshaller : public FBaseTextLayoutMarshaller
{
public:
	explicit FMaterialCodeLineNumbersMarshaller(const FTextBlockStyle& InStyle)
		: Style(InStyle)
		, ErrorStyle(InStyle)
	{
		ErrorStyle.SetColorAndOpacity(FAppStyle::Get().GetSlateColor("Colors.Error"));
	}

	// Marks the lines numbered InErrorLines, from 1.
	void SetErrorLines(TSet<int32> InErrorLines)
	{
		ErrorLines = MoveTemp(InErrorLines);
		MakeDirty();
	}

	virtual void SetText(const FString& SourceString, FTextLayout& TargetTextLayout) override
	{
		TArray<FString> Lines;
		SourceString.ParseIntoArray(Lines, TEXT("\n"), false);
		TArray<FTextLayout::FNewLineData> NewLines;
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			TSharedRef<FString> Line = MakeShared<FString>(MoveTemp(Lines[Index]));
			TArray<TSharedRef<IRun>> Runs;
			Runs.Add(FSlateTextRun::Create(FRunInfo(), Line, ErrorLines.Contains(Index + 1) ? ErrorStyle : Style));
			NewLines.Emplace(MoveTemp(Line), MoveTemp(Runs));
		}
		TargetTextLayout.AddLines(NewLines);
	}

	virtual void GetText(FString& TargetString, const FTextLayout& SourceTextLayout) override
	{
		SourceTextLayout.GetAsText(TargetString);
	}

private:
	FTextBlockStyle Style;
	FTextBlockStyle ErrorStyle;
	TSet<int32> ErrorLines;
};

// The compile errors Expression raised when Material last compiled.
static TArray<FString> GatherErrors(const UMaterial* Material, const UMaterialExpression* Expression)
{
	TArray<FString> Errors;
	const FMaterialResource* Resource = Material && Expression ? Material->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
	if (!Resource)
	{
		return Errors;
	}

	// The errors and the expressions raising them are index-aligned.
	const TArray<FString>& CompileErrors = Resource->GetCompileErrors();
	const TArray<UMaterialExpression*>& ErrorExpressions = Resource->GetErrorExpressions();
	for (int32 Index = 0; Index < CompileErrors.Num() && Index < ErrorExpressions.Num(); ++Index)
	{
		if (ErrorExpressions[Index] == Expression)
		{
			Errors.Add(CompileErrors[Index]);
		}
	}
	return Errors;
}

// The text of the line number gutter, which scrolls to the offset of the code rather than following a cursor.
class SMaterialCodeLineNumbers : public SMultiLineEditableText
{
public:
	void ScrollToFraction(float OffsetFraction)
	{
		OnVScrollBarMoved(OffsetFraction);
	}
};

void SMaterialUMSLCodeView::Construct(const FArguments& InArgs, UMaterialExpressionUMSL* InExpression)
{
	Expression = InExpression;
	ExpressionCode = InExpression ? InExpression->Code : FString();
	Material = InArgs._Material;

	const ISlateStyle& Style = FAppStyle::Get();

	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
	Content->AddSlot()
	.AutoHeight()
	.Padding(FMargin(4.0f, 4.0f, 4.0f, 0.0f))
	[
		SAssignNew(FindBox, SSearchBox)
		.Visibility_Lambda([this]() { return bFindVisible ? EVisibility::Visible : EVisibility::Collapsed; })
		.HintText(LOCTEXT("FindHint", "Find in code (Enter: next, Shift+Enter: previous, Esc: close)"))
		.SelectAllTextWhenFocused(true)
		.SearchResultData(this, &SMaterialUMSLCodeView::GetFindResults)
		.OnTextChanged_Lambda([this](const FText& Text)
		{
			if (!CodeText->GetSearchText().EqualTo(Text))
			{
				CodeText->BeginSearch(Text);
			}
		})
		.OnSearch_Lambda([this](SSearchBox::SearchDirection Direction) { FindNext(Direction == SSearchBox::Previous); })
		.OnKeyDownHandler(this, &SMaterialUMSLCodeView::OnFindKeyDown)
	];

	// The text box of SMultiLineEditableTextBox doesn't expose the selection, which indenting lines edits.
	const FEditableTextBoxStyle& BoxStyle = Style.GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
	TSharedRef<SScrollBar> HScrollBar = SNew(SScrollBar).Orientation(Orient_Horizontal).Style(&BoxStyle.ScrollBarStyle);
	TSharedRef<SScrollBar> VScrollBar = SNew(SScrollBar).Orientation(Orient_Vertical).Style(&BoxStyle.ScrollBarStyle);
	CodeVScrollBar = VScrollBar;
	CodeHScrollBar = HScrollBar;

	// The gutter lays its numbers out like the code its lines, in the font of the highlighted code and a dimmer color, and
	// scrolls with it.
	CodeStyle = Style.GetWidgetStyle<FTextBlockStyle>("SyntaxHighlight.SourceCode.Normal");
	LineNumbersStyle = CodeStyle;
	LineNumbersStyle.SetColorAndOpacity(FSlateColor::UseSubduedForeground());
	TSharedRef<SScrollBar> LineNumbersScrollBar = SNew(SScrollBar).Orientation(Orient_Vertical);
	LineNumbersMarshaller = MakeShared<FMaterialCodeLineNumbersMarshaller>(LineNumbersStyle);
	Content->AddSlot()
	.FillHeight(1.0f)
	[
		SNew(SBorder)
		.BorderImage(&BoxStyle.BackgroundImageNormal)
		.Padding(BoxStyle.Padding)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SAssignNew(LineNumbersText, SMaterialCodeLineNumbers)
					.TextStyle(&LineNumbersStyle)
					.AutoWrapText(false)
					.Margin(FMargin(8.0f, 4.0f, 8.0f, 4.0f))
					.Justification(ETextJustify::Right)
					.Marshaller(LineNumbersMarshaller)
					.Text(this, &SMaterialUMSLCodeView::GetLineNumbers)
					.IsReadOnly(true)
					.VScrollBar(LineNumbersScrollBar)
					.Visibility(EVisibility::HitTestInvisible)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SAssignNew(CodeText, SMultiLineEditableText)
						.TextStyle(&CodeStyle)
						.AutoWrapText(false)
						.Margin(FMargin(4.0f))
						.Text(this, &SMaterialUMSLCodeView::GetCode)
						.OnTextChanged(this, &SMaterialUMSLCodeView::OnCodeChanged)
						.OnTextCommitted(this, &SMaterialUMSLCodeView::OnCodeCommitted)
						.OnKeyDownHandler(this, &SMaterialUMSLCodeView::OnCodeKeyDown)
						.OnIsTypedCharValid_Lambda([](const TCHAR Char) { return true; })
						.OnKeyCharHandler_Lambda([this](const FGeometry&, const FCharacterEvent& InCharacterEvent)
						{
							// OnCodeKeyDown handles Tab, so the tab it types mustn't be typed again.
							const TCHAR Char = InCharacterEvent.GetCharacter();
							// Ctrl+Space opens the completions in OnCodeKeyDown, and types nothing.
							if (Char == TEXT('\t') || (Char == TEXT(' ') && InCharacterEvent.IsControlDown()))
							{
								return FReply::Handled();
							}
							if (Char == TEXT('}') && TypeUnindentedClosingBrace())
							{
								CloseCompletions();
								return FReply::Handled();
							}
							// A character of a name changes the name being completed, and '.' or "::" start one. Any other ends it.
							bUpdateCompletionsOnChange = FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT(':') || Char == TEXT('.');
							if (!bUpdateCompletionsOnChange)
							{
								CloseCompletions();
							}
							return FReply::Unhandled();
						})
						.Marshaller(UE::MaterialEditor::CreateUMSLCodeHighlighter())
						.HScrollBar(HScrollBar)
						.VScrollBar(VScrollBar)
					]
					// The popup of completions opens below its anchor, placed under the name being completed.
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(TAttribute<FMargin>::CreateLambda([this]() { return CompletionsPadding; }))
					[
						SAssignNew(CompletionsAnchor, SMenuAnchor)
						.Placement(MenuPlacement_BelowAnchor)
						.Method(EPopupMethod::UseCurrentWindow)
						.Visibility(EVisibility::SelfHitTestInvisible)
						.MenuContent(MakeCompletionsPopup())
						[
							SNew(SSpacer)
							.Size(FVector2D(1.0f, 1.0f))
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					VScrollBar
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				HScrollBar
			]
		]
	];

	Content->AddSlot()
	.AutoHeight()
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("Brushes.Recessed"))
		.Padding(FMargin(6.0f, 4.0f))
		.Visibility_Lambda([this]()
		{
			return GetErrors().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
		})
		[
			SNew(STextBlock)
			.Text(this, &SMaterialUMSLCodeView::GetErrors)
			.ColorAndOpacity(Style.GetSlateColor("Colors.Error"))
			.AutoWrapText(true)
		]
	];

	ChildSlot
	[
		Content
	];
}

void SMaterialUMSLCodeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// The gutter has as many lines as the code, of the same height, so it scrolls to the same fraction.
	LineNumbersText->ScrollToFraction(CodeVScrollBar->DistanceFromTop());
	FollowExpressionCode();
	UpdateErrors();

	// The code applies once the user stops typing, like an edit of the graph, which retranslates the material.
	if (PendingCode.IsSet() && FPlatformTime::Seconds() - LastEditTime >= ApplyDelaySeconds)
	{
		ApplyPendingCode();
	}

	if (PendingCursorLocation.IsSet())
	{
		const FTextLocation Location = PendingCursorLocation.GetValue();
		PendingCursorLocation.Reset();
		FSlateApplication::Get().SetKeyboardFocus(CodeText, EFocusCause::SetDirectly);
		CodeText->GoTo(Location);
		CodeText->ScrollTo(Location);
	}

	// The name being completed is on the line it started on.
	if (CompletionsAnchor->IsOpen() && CodeText->GetCursorLocation().GetLineIndex() != CompletionStart.GetLineIndex())
	{
		CloseCompletions();
	}
}

void SMaterialUMSLCodeView::ApplyPendingCode()
{
	if (!PendingCode.IsSet())
	{
		return;
	}

	// Reset first: applying the code updates the material editor, which may come back here, e.g. by moving the focus.
	const FString NewCode = MoveTemp(PendingCode.GetValue());
	PendingCode.Reset();
	if (UMaterialExpressionUMSL* Edited = Expression.Get())
	{
		UMaterialUMSLEditingLibrary::SetCode(Edited, NewCode);
	}
}

void SMaterialUMSLCodeView::DiscardPendingCode()
{
	if (!PendingCode.IsSet())
	{
		return;
	}

	// Setting its text makes the text box read the code of the expression, which it doesn't follow while it has the focus.
	PendingCode.Reset();
	CodeText->SetText(TAttribute<FText>::CreateSP(this, &SMaterialUMSLCodeView::GetCode));
}

void SMaterialUMSLCodeView::GoToLocation(int32 Line, int32 Column)
{
	PendingCursorLocation = FTextLocation(FMath::Max(Line - 1, 0), FMath::Max(Column - 1, 0));
}

FText SMaterialUMSLCodeView::GetLineNumbers() const
{
	// The gutter is made before the text box of the code, and shows a single line until the next frame.
	const SMultiLineEditableText* Text = CodeText.Get();
	const int32 NumLines = Text ? FMath::Max(Text->GetTextLineCount(), 1) : 1;
	if (NumLines != NumLineNumbers)
	{
		TStringBuilder<1024> Numbers;
		for (int32 Line = 1; Line <= NumLines; ++Line)
		{
			Numbers << (Line > 1 ? TEXT("\n") : TEXT("")) << Line;
		}
		NumLineNumbers = NumLines;
		LineNumbers = FText::FromString(Numbers.ToString());
	}
	return LineNumbers;
}

FText SMaterialUMSLCodeView::GetCode() const
{
	const UMaterialExpressionUMSL* Shown = Expression.Get();
	return Shown ? FText::FromString(Shown->Code) : LOCTEXT("ExpressionDeleted", "The expression no longer exists.");
}

void SMaterialUMSLCodeView::FollowExpressionCode()
{
	const UMaterialExpressionUMSL* Shown = Expression.Get();
	const FString Code = Shown ? Shown->Code : FString();
	if (!Shown || Code.Equals(ExpressionCode, ESearchCase::CaseSensitive))
	{
		return;
	}
	ExpressionCode = Code;

	// Without the focus the text box follows the code by itself.
	if (PendingCode.IsSet() || !CodeText->HasKeyboardFocus())
	{
		return;
	}

	// Applied pending code is already the text: only code edited elsewhere is read again, which moves the cursor.
	if (!NormalizeCodeLineBreaks(CodeText->GetPlainText().ToString()).Equals(NormalizeCodeLineBreaks(ExpressionCode), ESearchCase::CaseSensitive))
	{
		CodeText->SetText(TAttribute<FText>::CreateSP(this, &SMaterialUMSLCodeView::GetCode));
	}
}

void SMaterialUMSLCodeView::UpdateErrors()
{
	const TArray<FString> ExpressionErrors = GatherErrors(Material.Get(), Expression.Get());
	FString NewErrors = FString::Join(ExpressionErrors, TEXT("\n"));
	if (NewErrors.Equals(Errors.ToString(), ESearchCase::CaseSensitive))
	{
		return;
	}

	// The lines the compiler located the errors at.
	TSet<int32> ErrorLines;
	for (const FString& Error : ExpressionErrors)
	{
		int32 Line = 0;
		int32 Column = 0;
		if (FUMSLCompiler::TryGetErrorLocation(Error, Line, Column))
		{
			ErrorLines.Add(Line);
		}
	}
	LineNumbersMarshaller->SetErrorLines(MoveTemp(ErrorLines));
	Errors = FText::FromString(MoveTemp(NewErrors));
}

FText SMaterialUMSLCodeView::GetErrors() const
{
	return Errors;
}

void SMaterialUMSLCodeView::OnCodeChanged(const FText& NewCode)
{
	// The text also changes when the text box reads the code of the expression again, and its line breaks may differ
	// from those of the code: only code that differs from the code of the expression is an edit to apply.
	if (bUpdateCompletionsOnChange)
	{
		bUpdateCompletionsOnChange = false;
		UpdateCompletions();
	}

	const UMaterialExpressionUMSL* Shown = Expression.Get();
	FString EditedCode = NormalizeCodeLineBreaks(NewCode.ToString());
	if (!Shown || EditedCode.Equals(NormalizeCodeLineBreaks(Shown->Code), ESearchCase::CaseSensitive))
	{
		PendingCode.Reset();
		return;
	}
	PendingCode = MoveTemp(EditedCode);
	LastEditTime = FPlatformTime::Seconds();
}

void SMaterialUMSLCodeView::OnCodeCommitted(const FText& NewCode, ETextCommit::Type CommitType)
{
	// The text box commits whenever it loses the focus, edited or not.
	ApplyPendingCode();
}

// Whether KeyEvent is the chord of a command of asset editors saving their asset, e.g. Ctrl+S.
static bool IsSaveAssetChord(const FKeyEvent& KeyEvent)
{
	const FInputChord Chord(KeyEvent.GetKey(), EModifierKey::FromBools(KeyEvent.IsControlDown(), KeyEvent.IsAltDown(), KeyEvent.IsShiftDown(), KeyEvent.IsCommandDown()));
	for (const TCHAR* CommandName : { TEXT("SaveAsset"), TEXT("SaveAssetAs") })
	{
		const TSharedPtr<FUICommandInfo> Command = FInputBindingManager::Get().FindCommandInContext(TEXT("AssetEditor"), CommandName);
		if (Command && Command->HasActiveChord(Chord))
		{
			return true;
		}
	}
	return false;
}

FReply SMaterialUMSLCodeView::OnCodeKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Saving the asset by its shortcut keeps the focus here, so the pending code applies first. The material editor then
	// saves it.
	if (IsSaveAssetChord(InKeyEvent))
	{
		ApplyPendingCode();
		return FReply::Unhandled();
	}

	// Handled here, these keys don't reach the material editor, whose Ctrl+F finds expressions rather than text.
	const FKey Key = InKeyEvent.GetKey();
	const bool bNoModifiers = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsShiftDown();

	if (Key == EKeys::SpaceBar && InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsShiftDown())
	{
		UpdateCompletions(true);
		return FReply::Handled();
	}
	if (CompletionsAnchor->IsOpen())
	{
		if (Key == EKeys::Up || Key == EKeys::Down)
		{
			SelectCompletion(Key == EKeys::Up ? -1 : 1);
			return FReply::Handled();
		}
		if ((Key == EKeys::Tab || Key == EKeys::Enter) && bNoModifiers)
		{
			AcceptCompletion();
			return FReply::Handled();
		}
		if (Key == EKeys::Escape)
		{
			CloseCompletions();
			return FReply::Handled();
		}
		if (Key == EKeys::BackSpace || Key == EKeys::Delete)
		{
			bUpdateCompletionsOnChange = true;
		}
		else if (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Home || Key == EKeys::End || Key == EKeys::PageUp || Key == EKeys::PageDown)
		{
			CloseCompletions();
		}
	}
	if (Key == EKeys::F && InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsShiftDown())
	{
		OpenFind();
		return FReply::Handled();
	}
	if (Key == EKeys::F3 && !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown())
	{
		FindNext(InKeyEvent.IsShiftDown());
		return FReply::Handled();
	}
	if (Key == EKeys::Escape && bFindVisible)
	{
		CloseFind();
		return FReply::Handled();
	}
	if (Key == EKeys::Enter && InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsShiftDown())
	{
		ApplyPendingCode();
		return FReply::Handled();
	}

	if (Key == EKeys::Tab && !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown())
	{
		const FTextSelection Selection = CodeText->GetSelection();
		if (!InKeyEvent.IsShiftDown() && Selection.GetBeginning().GetLineIndex() == Selection.GetEnd().GetLineIndex())
		{
			CodeText->InsertTextAtCursor(TEXT("\t"));
		}
		else if (!InKeyEvent.IsShiftDown())
		{
			EditSelectedLines([](const FString& Line) { return Line.IsEmpty() ? Line : TEXT("\t") + Line; });
		}
		else
		{
			// One tab, or up to four spaces.
			EditSelectedLines([](const FString& Line)
			{
				int32 NumSpaces = 0;
				while (NumSpaces < 4 && NumSpaces < Line.Len() && Line[NumSpaces] == TEXT(' '))
				{
					++NumSpaces;
				}
				return Line.StartsWith(TEXT("\t")) ? Line.Mid(1) : Line.Mid(NumSpaces);
			});
		}
		return FReply::Handled();
	}
	if (Key == EKeys::Enter && bNoModifiers)
	{
		InsertLineBreak();
		return FReply::Handled();
	}
	if (Key == EKeys::Slash && InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown())
	{
		// Comments out the lines, unless they all are already.
		const TArray<FString> Lines = GetLines();
		int32 FirstLine = 0;
		int32 LastLine = 0;
		GetSelectedLines(FirstLine, LastLine);
		bool bAllCommented = true;
		for (int32 LineIndex = FirstLine; LineIndex <= LastLine && Lines.IsValidIndex(LineIndex); ++LineIndex)
		{
			const FString Trimmed = Lines[LineIndex].TrimStart();
			bAllCommented &= Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("//"));
		}
		EditSelectedLines([bAllCommented](const FString& Line)
		{
			const FString Trimmed = Line.TrimStart();
			const FString Indentation = Line.Left(Line.Len() - Trimmed.Len());
			if (Trimmed.IsEmpty())
			{
				return Line;
			}
			if (!bAllCommented)
			{
				return Indentation + TEXT("// ") + Trimmed;
			}
			const FString Uncommented = Trimmed.Mid(2);
			return Indentation + (Uncommented.StartsWith(TEXT(" ")) ? Uncommented.Mid(1) : Uncommented);
		});
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SMaterialUMSLCodeView::OnFindKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Enter || Key == EKeys::F3)
	{
		FindNext(InKeyEvent.IsShiftDown());
		return FReply::Handled();
	}
	if (Key == EKeys::Escape)
	{
		CloseFind();
		return FReply::Handled();
	}
	if (Key == EKeys::F && InKeyEvent.IsControlDown())
	{
		OpenFind();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SMaterialUMSLCodeView::InsertLineBreak()
{
	const FTextLocation Cursor = CodeText->GetCursorLocation();
	const TArray<FString> Lines = GetLines();
	const FString Before = Lines.IsValidIndex(Cursor.GetLineIndex()) ? Lines[Cursor.GetLineIndex()].Left(Cursor.GetOffset()) : FString();

	int32 IndentationLength = 0;
	while (IndentationLength < Before.Len() && (Before[IndentationLength] == TEXT('\t') || Before[IndentationLength] == TEXT(' ')))
	{
		++IndentationLength;
	}
	FString Indentation = Before.Left(IndentationLength);
	if (Before.TrimEnd().EndsWith(TEXT("{")))
	{
		Indentation += TEXT("\t");
	}
	CodeText->InsertTextAtCursor(TEXT("\n") + Indentation);
}

bool SMaterialUMSLCodeView::TypeUnindentedClosingBrace()
{
	if (CodeText->AnyTextSelected())
	{
		return false;
	}
	const FTextLocation Cursor = CodeText->GetCursorLocation();
	const TArray<FString> Lines = GetLines();
	if (!Lines.IsValidIndex(Cursor.GetLineIndex()))
	{
		return false;
	}
	const FString Before = Lines[Cursor.GetLineIndex()].Left(Cursor.GetOffset());
	if (Before.IsEmpty() || !Before.TrimStart().IsEmpty())
	{
		return false;
	}

	// One tab, or up to four spaces, like Shift+Tab.
	int32 NumRemoved = 1;
	if (Before.EndsWith(TEXT(" ")))
	{
		while (NumRemoved < 4 && NumRemoved < Before.Len() && Before[Before.Len() - NumRemoved - 1] == TEXT(' '))
		{
			++NumRemoved;
		}
	}
	CodeText->SelectText(FTextLocation(Cursor.GetLineIndex(), 0), Cursor);
	CodeText->InsertTextAtCursor(Before.LeftChop(NumRemoved) + TEXT("}"));
	return true;
}

void SMaterialUMSLCodeView::EditSelectedLines(TFunctionRef<FString(const FString& Line)> EditLine)
{
	const TArray<FString> Lines = GetLines();
	int32 FirstLine = 0;
	int32 LastLine = 0;
	GetSelectedLines(FirstLine, LastLine);
	if (!Lines.IsValidIndex(FirstLine) || !Lines.IsValidIndex(LastLine))
	{
		return;
	}

	TArray<FString> NewLines;
	bool bChanged = false;
	for (int32 LineIndex = FirstLine; LineIndex <= LastLine; ++LineIndex)
	{
		NewLines.Add(EditLine(Lines[LineIndex]));
		bChanged |= !NewLines.Last().Equals(Lines[LineIndex], ESearchCase::CaseSensitive);
	}
	if (!bChanged)
	{
		return;
	}

	// The edit moves the name being completed, e.g. on Shift+Tab.
	CloseCompletions();

	const bool bHadSelection = CodeText->AnyTextSelected();
	const FTextLocation Cursor = CodeText->GetCursorLocation();
	CodeText->SelectText(FTextLocation(FirstLine, 0), FTextLocation(LastLine, Lines[LastLine].Len()));
	CodeText->InsertTextAtCursor(FString::Join(NewLines, TEXT("\n")));
	if (bHadSelection)
	{
		CodeText->SelectText(FTextLocation(FirstLine, 0), FTextLocation(LastLine, NewLines.Last().Len()));
	}
	else
	{
		// The cursor stays by the character it was by.
		const int32 Shift = NewLines[0].Len() - Lines[FirstLine].Len();
		CodeText->GoTo(FTextLocation(FirstLine, FMath::Clamp(Cursor.GetOffset() + Shift, 0, NewLines[0].Len())));
	}
}

void SMaterialUMSLCodeView::GetSelectedLines(int32& OutFirstLine, int32& OutLastLine) const
{
	const FTextSelection Selection = CodeText->GetSelection();
	OutFirstLine = Selection.GetBeginning().GetLineIndex();
	OutLastLine = Selection.GetEnd().GetLineIndex();
	if (OutLastLine > OutFirstLine && Selection.GetEnd().GetOffset() == 0)
	{
		// A selection ending at the start of a line doesn't select that line.
		--OutLastLine;
	}
}

TArray<FString> SMaterialUMSLCodeView::GetLines() const
{
	TArray<FString> Lines;
	CodeText->GetPlainText().ToString().ParseIntoArray(Lines, TEXT("\n"), false);
	for (FString& Line : Lines)
	{
		Line.RemoveFromEnd(TEXT("\r"));
	}
	return Lines;
}

void SMaterialUMSLCodeView::OpenFind()
{
	bFindVisible = true;
	const FString SelectedText = CodeText->GetSelectedText().ToString();
	if (!SelectedText.IsEmpty() && !SelectedText.Contains(TEXT("\n")))
	{
		FindBox->SetText(FText::FromString(SelectedText));
	}
	FSlateApplication::Get().SetKeyboardFocus(FindBox, EFocusCause::SetDirectly);
}

void SMaterialUMSLCodeView::CloseFind()
{
	bFindVisible = false;
	CodeText->BeginSearch(FText::GetEmpty());
	FSlateApplication::Get().SetKeyboardFocus(CodeText, EFocusCause::SetDirectly);
}

void SMaterialUMSLCodeView::FindNext(bool bReverse)
{
	if (FindBox->GetText().IsEmpty())
	{
		OpenFind();
		return;
	}
	if (!CodeText->GetSearchText().EqualTo(FindBox->GetText()))
	{
		CodeText->BeginSearch(FindBox->GetText(), ESearchCase::IgnoreCase, bReverse);
	}
	else
	{
		CodeText->AdvanceSearch(bReverse);
	}
}

TOptional<SSearchBox::FSearchResultData> SMaterialUMSLCodeView::GetFindResults() const
{
	if (!bFindVisible || FindBox->GetText().IsEmpty())
	{
		return {};
	}
	return SSearchBox::FSearchResultData{ CodeText->GetNumSearchResults(), CodeText->GetSearchResultIndex() };
}

void SMaterialUMSLCodeView::UpdateCompletions(bool bForce)
{
	const UMaterialExpressionUMSL* Shown = Expression.Get();
	const TArray<FString> Lines = GetLines();
	const FTextLocation Cursor = CodeText->GetCursorLocation();
	if (!Shown || !Lines.IsValidIndex(Cursor.GetLineIndex()))
	{
		CloseCompletions();
		return;
	}

	// The offset of the cursor in the code, its lines joined by '\n'.
	const FString Code = FString::Join(Lines, TEXT("\n"));
	int32 Offset = Cursor.GetOffset();
	for (int32 LineIndex = 0; LineIndex < Cursor.GetLineIndex(); ++LineIndex)
	{
		Offset += Lines[LineIndex].Len() + 1;
	}
	int32 PrefixStart = 0;
	TArray<FUMSLCompletion> Found = FUMSLCompiler::GetCompletions(Code, Offset, Shown->GetCompletionHost(), PrefixStart);
	const FStringView Prefix = FStringView(Code).Mid(PrefixStart, Offset - PrefixStart);

	// Without a typed name the popup only opens after '.' or "::", or when asked.
	const bool bAfterQualifier = PrefixStart >= 1 && (Code[PrefixStart - 1] == TEXT('.') || (PrefixStart >= 2 && Code[PrefixStart - 1] == TEXT(':') && Code[PrefixStart - 2] == TEXT(':')));
	if (Found.IsEmpty() || (Prefix.IsEmpty() && !bAfterQualifier && !bForce))
	{
		CloseCompletions();
		return;
	}

	Completions.Reset();
	for (FUMSLCompletion& Completion : Found)
	{
		Completions.Add(MakeShared<FUMSLCompletion>(MoveTemp(Completion)));
	}
	CompletionStart = FTextLocation(Cursor.GetLineIndex(), Cursor.GetOffset() - Prefix.Len());

	// The code font is monospace, but tabs are wider than other characters: the line is measured up to the name. The
	// text box scrolls by fractions of the height of its lines and of the width of its longest line.
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const float LineHeight = FontMeasure->GetMaxCharacterHeight(CodeStyle.Font);
	float MaxLineWidth = 0.0f;
	for (const FString& Line : Lines)
	{
		MaxLineWidth = FMath::Max(MaxLineWidth, (float)FontMeasure->Measure(Line, CodeStyle.Font).X);
	}
	const float X = FontMeasure->Measure(Lines[Cursor.GetLineIndex()].Left(CompletionStart.GetOffset()), CodeStyle.Font).X - CodeHScrollBar->DistanceFromTop() * MaxLineWidth;
	const float Y = (Cursor.GetLineIndex() + 1) * LineHeight - CodeVScrollBar->DistanceFromTop() * Lines.Num() * LineHeight;
	const float TextMargin = 4.0f;
	CompletionsPadding = FMargin(FMath::Max(0.0f, TextMargin + X), FMath::Max(0.0f, TextMargin + Y), 0.0f, 0.0f);

	CompletionsList->RequestListRefresh();
	CompletionsList->SetSelection(Completions[0]);
	CompletionsList->RequestScrollIntoView(Completions[0]);
	if (!CompletionsAnchor->IsOpen())
	{
		CompletionsAnchor->SetIsOpen(true, false);
	}
}

void SMaterialUMSLCodeView::CloseCompletions()
{
	if (CompletionsAnchor && CompletionsAnchor->IsOpen())
	{
		CompletionsAnchor->SetIsOpen(false);
	}
}

void SMaterialUMSLCodeView::AcceptCompletion()
{
	const TArray<TSharedPtr<FUMSLCompletion>> Selected = CompletionsList->GetSelectedItems();
	CloseCompletions();
	if (Selected.IsEmpty())
	{
		return;
	}
	CodeText->SelectText(CompletionStart, CodeText->GetCursorLocation());
	CodeText->InsertTextAtCursor(Selected[0]->Name);
	FSlateApplication::Get().SetKeyboardFocus(CodeText, EFocusCause::SetDirectly);
}

void SMaterialUMSLCodeView::SelectCompletion(int32 Delta)
{
	if (Completions.IsEmpty())
	{
		return;
	}
	const TArray<TSharedPtr<FUMSLCompletion>> Selected = CompletionsList->GetSelectedItems();
	const int32 Current = Selected.IsEmpty() ? 0 : Completions.IndexOfByKey(Selected[0]);
	const TSharedPtr<FUMSLCompletion>& Next = Completions[FMath::Clamp(Current + Delta, 0, Completions.Num() - 1)];
	CompletionsList->SetSelection(Next);
	CompletionsList->RequestScrollIntoView(Next);
}

TSharedRef<SWidget> SMaterialUMSLCodeView::MakeCompletionsPopup()
{
	const ISlateStyle& Style = FAppStyle::Get();
	return SNew(SBorder)
		.BorderImage(Style.GetBrush("Menu.Background"))
		.Padding(FMargin(2.0f))
		[
			SNew(SBox)
			.WidthOverride(520.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.MaxDesiredHeight(220.0f)
					[
						SAssignNew(CompletionsList, SListView<TSharedPtr<FUMSLCompletion>>)
						.ListItemsSource(&Completions)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SMaterialUMSLCodeView::MakeCompletionRow)
						.OnMouseButtonDoubleClick_Lambda([this](TSharedPtr<FUMSLCompletion>) { AcceptCompletion(); })
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, 2.0f))
				[
					SNew(SSeparator)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(6.0f, 2.0f))
				[
					SNew(STextBlock)
					.TextStyle(&CodeStyle)
					.Text(this, &SMaterialUMSLCodeView::GetSelectedDeclaration)
					.AutoWrapText(true)
				]
			]
		];
}

TSharedRef<ITableRow> SMaterialUMSLCodeView::MakeCompletionRow(TSharedPtr<FUMSLCompletion> Completion, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FUMSLCompletion>>, OwnerTable)
		.Padding(FMargin(4.0f, 1.0f))
		[
			SNew(STextBlock)
			.TextStyle(&CodeStyle)
			.Text(FText::FromString(Completion->Name))
		];
}

FText SMaterialUMSLCodeView::GetSelectedDeclaration() const
{
	const TArray<TSharedPtr<FUMSLCompletion>> Selected = CompletionsList ? CompletionsList->GetSelectedItems() : TArray<TSharedPtr<FUMSLCompletion>>();
	return Selected.IsEmpty() ? FText::GetEmpty() : FText::FromString(Selected[0]->Declaration);
}

#undef LOCTEXT_NAMESPACE
