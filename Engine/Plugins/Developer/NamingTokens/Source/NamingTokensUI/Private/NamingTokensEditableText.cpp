// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokensEditableText.h"

#include "NamingTokensStringSyntaxHighlighterMarshaller.h"
#include "SNamingTokensEditableTextBox.h"

UNamingTokensEditableText::UNamingTokensEditableText()
{
	ArgumentStyle = FNamingTokensStringSyntaxHighlighterMarshaller::GetDefaultArgumentStyle();
}

const FText& UNamingTokensEditableText::GetResolvedText() const
{
	check(MyNamingTokensEditableText.IsValid());
	return MyNamingTokensEditableText->GetResolvedText();
}

const FText& UNamingTokensEditableText::GetTokenizedText() const
{
	check(MyNamingTokensEditableText.IsValid());
	return MyNamingTokensEditableText->GetTokenizedText();
}

void UNamingTokensEditableText::SetWidgetArgumentStyle(const FTextBlockStyle& InWidgetStyle)
{
	check(MyNamingTokensEditableText.IsValid());
	MyNamingTokensEditableText->SetArgumentStyle(&InWidgetStyle);
}

#if WITH_EDITOR
void UNamingTokensEditableText::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UNamingTokensEditableText, Text)
		|| PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UNamingTokensEditableText, bDisplayResolvedTextInDesigner))
	{
		if (MyNamingTokensEditableText.IsValid())
		{
			MyNamingTokensEditableText->SetTokenizedText(Text);
		}
		SynchronizeProperties();
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
#endif

TSharedRef<SWidget> UNamingTokensEditableText::RebuildWidget()
{
	// We only use text box style, but slate needs editable text box style.
	EditableTextBoxStyle = MakeShared<FEditableTextBoxStyle>(FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"));
	EditableTextBoxStyle->SetTextStyle(WidgetStyle);
	
	MyNamingTokensEditableText = SNew(SNamingTokensEditableTextBox)
		.Text(GetText())
		.IsReadOnly(GetIsReadOnly())
#if WITH_EDITOR
		.CanDisplayResolvedText(MakeAttributeUObject(this, &UNamingTokensEditableText::CanDisplayResolvedTextInEditor))
#endif
		.AllowMultiLine(bIsMultiline)
		.Style(&*EditableTextBoxStyle)
		.ArgumentStyle(&ArgumentStyle);

	// Make sure our primary editable text (managed by parent) points to the editable text we create from the naming tokens slate text box.
	MyMultiLineEditableText	= MyNamingTokensEditableText->GetEditableText();

	return MyMultiLineEditableText.ToSharedRef();
}

void UNamingTokensEditableText::SynchronizeProperties()
{
	// Skip parent call, we want to avoid setting the text directly and use our bound text attribute instead.
	UWidget::SynchronizeProperties();

	if (!MyMultiLineEditableText.IsValid())
	{
		return;
	}
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const TAttribute<FText> HintTextBinding = PROPERTY_BINDING(FText, HintText);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	EditableTextBoxStyle->SetTextStyle(WidgetStyle);
	MyNamingTokensEditableText->SetNormalStyle(&*EditableTextBoxStyle);
	MyNamingTokensEditableText->SetArgumentStyle(&ArgumentStyle);
	
	MyMultiLineEditableText->SetText(MyNamingTokensEditableText->GetBoundText());
	MyMultiLineEditableText->SetHintText(HintTextBinding);
	MyMultiLineEditableText->SetAllowContextMenu(AllowContextMenu);
	MyMultiLineEditableText->SetIsReadOnly(GetIsReadOnly());
	MyMultiLineEditableText->SetVirtualKeyboardDismissAction(VirtualKeyboardDismissAction);
	MyMultiLineEditableText->SetSelectAllTextWhenFocused(GetSelectAllTextWhenFocused());
	MyMultiLineEditableText->SetClearTextSelectionOnFocusLoss(GetClearTextSelectionOnFocusLoss());
	MyMultiLineEditableText->SetRevertTextOnEscape(GetRevertTextOnEscape());
	MyMultiLineEditableText->SetClearKeyboardFocusOnCommit(GetClearKeyboardFocusOnCommit());

	Super::SynchronizeTextLayoutProperties(*MyMultiLineEditableText);
}

void UNamingTokensEditableText::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyNamingTokensEditableText.Reset();
}

#if WITH_EDITOR
bool UNamingTokensEditableText::CanDisplayResolvedTextInEditor() const
{
	if (IsDesignTime())
	{
		return bDisplayResolvedTextInDesigner;
	}

	return true;
}
#endif