// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STakesCVarNameInputBox.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Layout/Margin.h"
#include "Layout/SlateRect.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreMiscDefines.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Types/SlateStructs.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

namespace UE::TakesCVarNameInputBox::Private
{

/** Fixed so the popup does not resize as the search narrows, which reads as flicker. */
constexpr float SuggestionListHeight = 250.0f;

/** Minimum possible width of the popup suggestion list. */
constexpr float SuggestionListMinWidth = 300.0f;

} // namespace UE::TakesCVarNameInputBox::Private

void STakesCVarNameInputBox::Construct(const FArguments& InArgs)
{
	TextAttribute = InArgs._Text;
	ProposedCVarsFilter = InArgs._ProposedCVarsFilter;
	OnCVarNameCommitted = InArgs._OnCVarNameCommitted;
	OnFilterConsoleObject = InArgs._OnFilterConsoleObject;
	OnVerifyCVarName = InArgs._OnVerifyCVarName;

	ChildSlot
		[
			SAssignNew(SuggestionBox, SMenuAnchor)
				.Method(EPopupMethod::CreateNewWindow)
				.Placement(InArgs._SuggestionListPlacement)
				[
					SAssignNew(InputText, SEditableTextBox)
						.Text(TextAttribute)
						.HintText(InArgs._HintText)
						.ToolTipText(this, &STakesCVarNameInputBox::GetTooltipText)
						.OnTextChanged(this, &STakesCVarNameInputBox::HandleTextChanged)
						.OnTextCommitted(this, &STakesCVarNameInputBox::HandleTextCommitted)
						.SelectAllTextWhenFocused(true)
						.RevertTextOnEscape(true)
						.ClearKeyboardFocusOnCommit(false)
				]
			.MenuContent
			(
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				.Padding(FMargin(2.0f))
				[
					SNew(SBox)
						.HeightOverride(UE::TakesCVarNameInputBox::Private::SuggestionListHeight)
						.MinDesiredWidth(UE::TakesCVarNameInputBox::Private::SuggestionListMinWidth)
						.MaxDesiredWidth(this, &STakesCVarNameInputBox::GetSuggestionListMaxWidth)
						[
							SAssignNew(SuggestionListView, SListView<TSharedPtr<FString>>)
								.ListItemsSource(&SuggestionList)
								.SelectionMode(ESelectionMode::Single)
								.OnGenerateRow(this, &STakesCVarNameInputBox::HandleGenerateSuggestionRow)
								.OnSelectionChanged(this, &STakesCVarNameInputBox::HandleSuggestionSelectionChanged)
						]
				]
			)
		];
}

FReply STakesCVarNameInputBox::OnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (!SuggestionBox->IsOpen())
	{
		return FReply::Unhandled();
	}

	const FKey PressedKey = InKeyEvent.GetKey();

	if (PressedKey == EKeys::Up || PressedKey == EKeys::Down)
	{
		StepSelection(PressedKey == EKeys::Up ? -1 : 1);
		PreviewSelectedSuggestion();
		return FReply::Handled();
	}

	if (PressedKey == EKeys::Tab)
	{
		StepSelection(InKeyEvent.IsShiftDown() ? -1 : 1);
		PreviewSelectedSuggestion();
		return FReply::Handled();
	}

	if (PressedKey == EKeys::Escape)
	{
		CloseSuggestions();
		RestoreBoundText();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FReply STakesCVarNameInputBox::OnFocusReceived(const FGeometry& InGeometry, const FFocusEvent& InFocusEvent)
{
	return FReply::Handled().SetUserFocus(InputText.ToSharedRef(), InFocusEvent.GetCause());
}

bool STakesCVarNameInputBox::SupportsKeyboardFocus() const
{
	return true;
}

void STakesCVarNameInputBox::HandleTextChanged(const FText& InText)
{
	if (bIgnoreProgrammaticChange)
	{
		return;
	}

	RefreshSuggestions(InText.ToString());
}

void STakesCVarNameInputBox::HandleTextCommitted(const FText& InText, ETextCommit::Type InCommitType)
{
	// The enter key is the only accept. ETextCommit::Default is an implicit commit caused by losing focus and
	// OnUserMovedFocus is a deliberate move away, so neither may rewrite the entry from a half-typed name.
	if (InCommitType != ETextCommit::OnEnter)
	{
		CloseSuggestions();
		RestoreBoundText();
		return;
	}

	CommitCVarName(InText.ToString());
}

void STakesCVarNameInputBox::HandleSuggestionSelectionChanged(TSharedPtr<FString> InSuggestion, ESelectInfo::Type InSelectInfo)
{
	if (bIgnoreProgrammaticChange || !InSuggestion.IsValid())
	{
		return;
	}

	SelectedSuggestion = SuggestionList.IndexOfByKey(InSuggestion);

	// Keyboard movement only previews; a click is the user settling on an entry.
	if (InSelectInfo == ESelectInfo::OnMouseClick)
	{
		CommitCVarName(*InSuggestion);
	}
}

TSharedRef<ITableRow> STakesCVarNameInputBox::HandleGenerateSuggestionRow(TSharedPtr<FString> InSuggestion, const TSharedRef<STableViewBase>& InOwnerTable)
{
	FText HelpText;
	if (const IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(**InSuggestion))
	{
		HelpText = ConsoleObject->GetDetailedHelp();
	}

	return SNew(STableRow<TSharedPtr<FString>>, InOwnerTable)
		[
			SNew(STextBlock)
				.Text(FText::FromString(*InSuggestion))
				.TextStyle(FAppStyle::Get(), "Log.Normal")
				.ColorAndOpacity(FSlateColor::UseForeground())
				.HighlightText(SuggestionHighlight)
				.ToolTipText(HelpText)
		];
}

void STakesCVarNameInputBox::RefreshSuggestions(const FString& InSearchText)
{
	SuggestionList.Reset();
	SelectedSuggestion = INDEX_NONE;
	SuggestionHighlight = FText::GetEmpty();

	if (InSearchText.IsEmpty())
	{
		CloseSuggestions();
		return;
	}

	TArray<FString> MatchingNames;

	// Resolved once per refresh rather than per candidate, since a bound attribute rebuilds the set on every read.
	const TSet<FString>& FilteredNames = ProposedCVarsFilter.Get();

	IConsoleManager::Get().ForEachConsoleObjectThatContains(
		FConsoleObjectVisitor::CreateLambda([this, &MatchingNames, &FilteredNames](const TCHAR* InName, IConsoleObject* InConsoleObject)
			{
				if (InConsoleObject == nullptr || !InConsoleObject->IsEnabled())
				{
					return;
				}

				// Commands have no value worth recording, so only variables are offered.
				if (InConsoleObject->AsVariable() == nullptr)
				{
					return;
				}

				FString CandidateName(InName);
				if (FilteredNames.Contains(CandidateName))
				{
					return;
				}

				if (OnFilterConsoleObject.IsBound() && !OnFilterConsoleObject.Execute(CandidateName, *InConsoleObject))
				{
					return;
				}

				MatchingNames.Emplace(MoveTemp(CandidateName));
			}),
		*InSearchText);

	MatchingNames.Sort([&InSearchText](const FString& InLhs, const FString& InRhs)
		{
			const bool bLhsStartsWith = InLhs.StartsWith(InSearchText);
			const bool bRhsStartsWith = InRhs.StartsWith(InSearchText);
			if (bLhsStartsWith != bRhsStartsWith)
			{
				return bLhsStartsWith;
			}

			return InLhs < InRhs;
		});

	SuggestionList.Reserve(MatchingNames.Num());
	for (FString& MatchingName : MatchingNames)
	{
		SuggestionList.Emplace(MakeShared<FString>(MoveTemp(MatchingName)));
	}

	SuggestionHighlight = FText::FromString(InSearchText);

	SuggestionListView->ClearSelection();
	SuggestionListView->RequestListRefresh();

	if (SuggestionList.IsEmpty())
	{
		CloseSuggestions();
		return;
	}

	// The false suppresses the focus change, which would pull the caret out of the text box.
	SuggestionBox->SetIsOpen(true, false);
	SuggestionListView->ScrollToTop();
}

void STakesCVarNameInputBox::StepSelection(int32 InStep)
{
	if (SuggestionList.IsEmpty())
	{
		return;
	}

	SelectedSuggestion += InStep;

	if (SelectedSuggestion < 0)
	{
		SelectedSuggestion = SuggestionList.Num() - 1;
	}
	else if (SelectedSuggestion >= SuggestionList.Num())
	{
		SelectedSuggestion = 0;
	}
}

void STakesCVarNameInputBox::PreviewSelectedSuggestion()
{
	if (!SuggestionList.IsValidIndex(SelectedSuggestion))
	{
		SuggestionListView->ClearSelection();
		return;
	}

	const TSharedPtr<FString> Suggestion = SuggestionList[SelectedSuggestion];

	bIgnoreProgrammaticChange = true;
	SuggestionListView->SetSelection(Suggestion);
	SuggestionListView->RequestScrollIntoView(Suggestion);

	// Replaces the Text attribute with a fixed value for the duration of the preview. RestoreBoundText puts
	// the attribute back once the interaction ends.
	InputText->SetText(FText::FromString(*Suggestion));
	bIgnoreProgrammaticChange = false;
}

void STakesCVarNameInputBox::CloseSuggestions()
{
	SuggestionBox->SetIsOpen(false);
	SelectedSuggestion = INDEX_NONE;
}

void STakesCVarNameInputBox::CommitCVarName(const FString& InCVarName)
{
	FText Error;
	if (OnVerifyCVarName.IsBound() && !OnVerifyCVarName.Execute(InCVarName, Error))
	{
		InputText->SetError(Error);
		return;
	}

	InputText->SetError(FText::GetEmpty());
	CloseSuggestions();

	OnCVarNameCommitted.ExecuteIfBound(InCVarName);

	// Rebound after the owner has written the name, so the box reads back the value it now holds.
	RestoreBoundText();
}

void STakesCVarNameInputBox::RestoreBoundText()
{
	if (!TextAttribute.IsBound())
	{
		return;
	}

	bIgnoreProgrammaticChange = true;
	InputText->SetText(TextAttribute);
	bIgnoreProgrammaticChange = false;
}

FOptionalSize STakesCVarNameInputBox::GetSuggestionListMaxWidth() const
{
	const FSlateRect WidgetRect(GetCachedGeometry().GetAbsolutePosition(), GetCachedGeometry().GetAbsolutePosition() + GetCachedGeometry().GetAbsoluteSize());
	const FSlateRect WorkArea = FSlateApplication::Get().GetWorkArea(WidgetRect);

	return FMath::Max(UE::TakesCVarNameInputBox::Private::SuggestionListMinWidth, WorkArea.GetSize().X - 12.0f);
}

FText STakesCVarNameInputBox::GetTooltipText() const
{
	const FString CurrentName = InputText->GetText().ToString();
	if (const IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(*CurrentName))
	{
		return ConsoleObject->GetDetailedHelp();
	}

	return FText::GetEmpty();
}
