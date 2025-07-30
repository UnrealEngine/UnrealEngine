// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNamingTokensEditableTextBox.h"

#include "NamingTokensEngineSubsystem.h"
#include "NamingTokensStringSyntaxHighlighterMarshaller.h"
#include "Utils/NamingTokenUtils.h"

#include "Engine/Engine.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "SlateOptMacros.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SPopUpErrorText.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SNamingTokensEditableTextBox"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SNamingTokensEditableTextBox::Construct(const FArguments& InArgs)
{
	if (InArgs._Style == nullptr)
	{
		SetNormalStyle(&FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"));		
	}
	else
	{
		SetNormalStyle(InArgs._Style);
	}

	if (InArgs._ArgumentStyle != nullptr)
	{
		SetArgumentStyle(InArgs._ArgumentStyle);
	}
	
	Marshaller = FNamingTokensStringSyntaxHighlighterMarshaller::Create(
		FNamingTokensStringSyntaxHighlighterMarshaller::FSyntaxTextStyle(TextBoxStyle->TextStyle,
			InArgs._ArgumentStyle ? *InArgs._ArgumentStyle
			: FNamingTokensStringSyntaxHighlighterMarshaller::GetDefaultArgumentStyle()));
	
	static const FVector2D ScrollBarThickness(9.0f, 9.0f);
	static const FMargin ErrorWidgetPadding(3, 0); 

	TokenizedText = InArgs._Text;
	ResolvedText = InArgs._ResolvedText;
	ValidArguments = InArgs._ValidArguments;

	OnValidateTokenizedText = InArgs._OnValidateTokenizedText;
	OnTokenizedTextChanged = InArgs._OnTextChanged;
	OnTokenizedTextCommitted = InArgs._OnTextCommitted;
	OnPreEvaluateTokens = InArgs._OnPreEvaluateNamingTokens;
	CanDisplayResolvedText = InArgs._CanDisplayResolvedText;

	DisplayTokenIcon = InArgs._DisplayTokenIcon;
	DisplayErrorMessage = InArgs._DisplayErrorMessage;
	DisplayBorderImage = InArgs._DisplayBorderImage;
	
	SetFilterArgs(InArgs._NamingTokenFilterArgs);
	SetContexts(InArgs._Contexts ? *InArgs._Contexts : TArray<UObject*>());
	
	ErrorReporting = SNew(SPopupErrorText);
	ErrorReporting->SetError(FText::GetEmpty());

	bHandlingEvaluation = !ResolvedText.IsSet();
	
	BoundText = MakeAttributeSP(this, &SNamingTokensEditableTextBox::GetText);
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(this, &SNamingTokensEditableTextBox::GetBorderImage)
		.BorderBackgroundColor(this, &SNamingTokensEditableTextBox::GetBorderBackgroundColor)
		.ForegroundColor(this, &SMultiLineEditableTextBox::GetForegroundColor)
		.VAlign(VAlign_Center)
		.Padding(TextBoxStyle->Padding)
		[
			SAssignNew(Box, SHorizontalBox)

			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.AutoWidth()
			.Padding(4, 0)
			[
				SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.TokenTextBox"))
					.Visibility_Lambda([this]()
					{
						return DisplayTokenIcon.Get(false) ? EVisibility::Visible : EVisibility::Collapsed;
					})
			]

			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.FillWidth(1.0f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.FillHeight(1.0f)
				[
					SAssignNew(EditableText, SMultiLineEditableText)
					.Text(BoundText)
					.TextStyle(&TextBoxStyle->TextStyle)
					.Marshaller(Marshaller)
					.AllowMultiLine(InArgs._AllowMultiLine)
					.IsReadOnly(InArgs._IsReadOnly)
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Margin(0.0f)
					.OnTextChanged(this, &SNamingTokensEditableTextBox::OnEditableTextChanged)
					.OnTextCommitted(this, &SNamingTokensEditableTextBox::OnEditableTextCommitted)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(HScrollBarBox, SBox)
					.Padding(TextBoxStyle->HScrollBarPadding)
					[
						SAssignNew(HScrollBar, SScrollBar)
						.Style(&TextBoxStyle->ScrollBarStyle)
						.Orientation(Orient_Horizontal)
						.Thickness(ScrollBarThickness)
					]
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(VScrollBarBox, SBox)
				.Padding(TextBoxStyle->VScrollBarPadding)
				[
					SAssignNew(VScrollBar, SScrollBar)
					.Style(&TextBoxStyle->ScrollBarStyle)
					.Orientation(Orient_Vertical)
					.Thickness(ScrollBarThickness)
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(ErrorWidgetPadding)
			[
				SNew(SBox)
				.Visibility_Lambda([this]()
				{
					return DisplayErrorMessage.Get(false) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				[
					ErrorReporting->AsWidget()
				]
			]
		]
	];

	if (bHandlingEvaluation)
	{
		OnEditableTextCommitted(TokenizedText.Get(), ETextCommit::Default);
	}
}

void SNamingTokensEditableTextBox::SetTokenizedText(const FText& InText)
{
	TokenizedText.Set(InText);
	EvaluateNamingTokens();
}

const FText& SNamingTokensEditableTextBox::GetResolvedText() const
{
	return ResolvedText.Get();
}

const FText& SNamingTokensEditableTextBox::GetTokenizedText() const
{
	return TokenizedText.Get();
}

void SNamingTokensEditableTextBox::SetNormalStyle(const FEditableTextBoxStyle* InStyle)
{
	if (InStyle)
	{
		TextBoxStyle = InStyle;
	}
	else
	{
		FArguments Defaults;
		TextBoxStyle = Defaults._Style;
	}

	check(TextBoxStyle);
	
	if (EditableText.IsValid())
	{
		EditableText->SetTextStyle(&TextBoxStyle->TextStyle);
	}

	if (Marshaller.IsValid())
	{
		Marshaller->SetNormalStyle(TextBoxStyle->TextStyle);
		Marshaller->MakeDirty();
	}
}

void SNamingTokensEditableTextBox::SetArgumentStyle(const FTextBlockStyle* InArgumentStyle)
{
	ArgumentStyle = InArgumentStyle;
	
	if (Marshaller.IsValid() && InArgumentStyle)
	{
		Marshaller->SetArgumentStyle(*InArgumentStyle);	
		Marshaller->MakeDirty();
	}
}

void SNamingTokensEditableTextBox::SetFilterArgs(const FNamingTokenFilterArgs* InFilterArgs)
{
	if (InFilterArgs)
	{
		NamingTokenFilterArgs = MakeShared<FNamingTokenFilterArgs>(*InFilterArgs);
	}
	else
	{
		NamingTokenFilterArgs.Reset();
	}
}

void SNamingTokensEditableTextBox::SetContexts(const TArray<UObject*>& InContexts)
{
	NamingTokenContexts = InContexts;
}

FText SNamingTokensEditableTextBox::GetText() const
{
	if (HasKeyboardFocus())
	{
		return TokenizedText.Get();
	}
	else
	{
		if (ResolvedText.IsSet() && CanDisplayResolvedText.Get())
		{
			return ResolvedText.Get();
		}
		else
		{
			return TokenizedText.Get();
		}
	}
}

const FSlateBrush* SNamingTokensEditableTextBox::GetBorderImage() const
{
	check(TextBoxStyle);
	check(EditableText.IsValid());

	if (DisplayBorderImage.IsSet() && !DisplayBorderImage.Get())
	{
		return nullptr;
	}

	if (EditableText->IsTextReadOnly())
	{
		return &TextBoxStyle->BackgroundImageReadOnly;
	}
	else if (EditableText->HasKeyboardFocus())
	{
		return &TextBoxStyle->BackgroundImageFocused;
	}
	else if (EditableText->IsHovered())
	{
		return &TextBoxStyle->BackgroundImageHovered;
	}
	else
	{
		return &TextBoxStyle->BackgroundImageNormal;
	}
}

FSlateColor SNamingTokensEditableTextBox::GetBorderBackgroundColor() const
{
	check(TextBoxStyle);
	return TextBoxStyle->BackgroundColor;
}

FSlateColor SNamingTokensEditableTextBox::GetForegroundColor() const
{
	check(TextBoxStyle);

	return HasKeyboardFocus()
		? TextBoxStyle->FocusedForegroundColor
		: TextBoxStyle->ForegroundColor;
}

void SNamingTokensEditableTextBox::SetError(const FText& InError) const
{
	ErrorReporting->SetError(InError);
}

bool SNamingTokensEditableTextBox::HasKeyboardFocus() const
{
	// Since keyboard focus is forwarded to our editable text, we will test it instead
	return SCompoundWidget::HasKeyboardFocus() || EditableText->HasKeyboardFocus();
}

FReply SNamingTokensEditableTextBox::OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent)
{
	FReply Reply = FReply::Handled();
	if ( InFocusEvent.GetCause() != EFocusCause::Cleared )
	{
		// Forward keyboard focus to our editable text widget
		Reply.SetUserFocus(EditableText.ToSharedRef(), InFocusEvent.GetCause());
	}

	return Reply;
}

FReply SNamingTokensEditableTextBox::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();
	if (Key == EKeys::Escape && EditableText->HasKeyboardFocus())
	{
		// Clear focus
		return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Cleared);
	}

	return FReply::Unhandled();
}

bool SNamingTokensEditableTextBox::ValidateTokenizedText(const FText& InTokenizedText)
{
	FTextBuilder ErrorMessageBuilder;
	FText ErrorMessage;

	if (!ValidateTokenBraces(InTokenizedText, ErrorMessage))
	{
		ErrorMessageBuilder.AppendLine(ErrorMessage);
	}

	// Only validate tokens if there were no other errors - it's expensive
	if (ErrorMessage.IsEmpty() && !ValidateTokenArgs(InTokenizedText, ErrorMessage))
	{
		ErrorMessageBuilder.AppendLine(ErrorMessage);
	}

	if (!ErrorMessageBuilder.IsEmpty())
	{
		ErrorMessage = ErrorMessageBuilder.ToText();
	}

	if (!ErrorMessage.IsEmpty()	&& OnValidateTokenizedText.IsBound())
	{
		OnValidateTokenizedText.Execute(InTokenizedText, ErrorMessage);
	}

	SetError(ErrorMessage);

	// If the error message is empty, the tokenized text is valid
	return ErrorMessage.IsEmpty();
}

bool SNamingTokensEditableTextBox::ValidateTokenBraces(const FText& InTokenizedText, FText& OutError)
{
	// Get number of open and close braces in string
	int32 OpenBraceCount = 0;
	int32 CloseBraceCount = 0;

	bool bLastBraceWasOpen = false;

	auto GetUnbalancedBracesMessage = []()
	{
		return LOCTEXT("TemplateTextUnbalancedBracingError", "An unbalanced brace was detected. Please ensure that all braces are properly closed.");
	};

	FString TextString = InTokenizedText.ToString();
	for (const TCHAR& Char : TextString)
	{
		if (Char == TEXT('{'))
		{
			++OpenBraceCount;

			// didn't close the last brace
			if (bLastBraceWasOpen)
			{
				OutError = GetUnbalancedBracesMessage();
				break;
			}

			bLastBraceWasOpen = true;
		}
		else if (Char == TEXT('}'))
		{
			++CloseBraceCount;
			bLastBraceWasOpen = false;
		}
	}

	if (OpenBraceCount != CloseBraceCount)
	{
		OutError = GetUnbalancedBracesMessage();
	}

	return OutError.IsEmpty();
}

bool SNamingTokensEditableTextBox::ValidateTokenArgs(const FText& InTokenizedText, FText& OutError)
{
	TConstArrayView<FString> ValidArgs = ValidArguments.Get();
	if (ValidArgs.IsEmpty())
	{
		// Always valid if no provided valid args to check against
		return true;
	}

	TArray<FString> FoundArgs;
	if (!ParseArgs(InTokenizedText.ToString(), FoundArgs))
	{
		// No args in tokenized text
		return true;
	}

	// Not particularly performant
	for (const FString& FoundArg : FoundArgs)
	{
		if (!ValidArgs.ContainsByPredicate([FoundArg](const FString& InValidArg)
		{
			return InValidArg.Equals(FoundArg, ESearchCase::IgnoreCase);
		}))
		{
			OutError = LOCTEXT("TemplateTextInvalidArgError", "An argument/token was found that doesn't match any of the provided valid argument names.");
			return false;
		}
	}

	return true;
}

bool SNamingTokensEditableTextBox::ParseArgs(const FString& InTokenizedTextString, TArray<FString>& OutArgs)
{
	OutArgs = UE::NamingTokens::Utils::GetTokenKeysFromString(InTokenizedTextString);
	return !OutArgs.IsEmpty();
}

void SNamingTokensEditableTextBox::OnEditableTextChanged(const FText& InTokenizedText)
{
	ValidateTokenizedText(InTokenizedText);

	OnTokenizedTextChanged.ExecuteIfBound(InTokenizedText);
}

void SNamingTokensEditableTextBox::OnEditableTextCommitted(const FText& InTokenizedText, ETextCommit::Type InCommitType)
{
	ValidateTokenizedText(InTokenizedText);

	if (!TokenizedText.IsBound())
	{
		TokenizedText.Set(InTokenizedText);
	}

	OnTokenizedTextCommitted.ExecuteIfBound(InTokenizedText, InCommitType);

	if (bHandlingEvaluation)
	{
		EvaluateNamingTokens();
	}
}

void SNamingTokensEditableTextBox::EvaluateNamingTokens()
{
	check(bHandlingEvaluation);

	OnPreEvaluateTokens.ExecuteIfBound();
	
	UNamingTokensEngineSubsystem* TokenSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	const FNamingTokenResultData EvaluationData = TokenSubsystem->EvaluateTokenText(TokenizedText.Get(),
		NamingTokenFilterArgs.IsValid() ? *NamingTokenFilterArgs : FNamingTokenFilterArgs(), NamingTokenContexts);

	ResolvedText.Set(EvaluationData.EvaluatedText);
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE
