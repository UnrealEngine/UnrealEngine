// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureManagerSettingsCustomization.h"

#include "Settings/CaptureManagerTemplateTokens.h"
#include "Settings/CaptureManagerSettings.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "NamingTokensEditorSubsystem.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CaptureManagerSettingsCustomization"

TSharedRef<IDetailCustomization> FCaptureManagerSettingsCustomization::MakeInstance()
{
	return MakeShared<FCaptureManagerSettingsCustomization>();
}

void FCaptureManagerSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	// Update current value when opening the settings page. Not safe to do under the settings object since there isn't
	// an explicit callback when the settings page is opened, and using a method like PostInitProperties fires on the CDO
	// early in the startup process.
	
	const TSharedRef<IPropertyHandle> AutomaticTokensHandle = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UCaptureManagerSettings, AutomaticTokens));
	IDetailPropertyRow* AutomaticTokensRow = InDetailBuilder.EditDefaultProperty(AutomaticTokensHandle);
	check(AutomaticTokensRow);
	
	AutomaticTokensRow->CustomWidget()
	.WholeRowContent()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.Padding(0.f, 4.f)
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(AutomaticTokensHandle->GetPropertyDisplayName())
			.Font(IDetailLayoutBuilder::GetDetailFontBold())
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SEditableText)
			.IsReadOnly(true)
			.Text_Raw(this, &FCaptureManagerSettingsCustomization::GetDisplayTokenText)
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
	];
}

FText FCaptureManagerSettingsCustomization::GetDisplayTokenText() const
{
	FString FormattedTokensString = TEXT("None");
	if (GEditor)
	{
		FNamingTokenFilterArgs Args;
		if (const TObjectPtr<const UCaptureManagerGeneralTokens> Tokens = GetDefault<UCaptureManagerSettings>()->GetGeneralTokens())
		{
			Args.NamespacesToInclude.Add(Tokens->GetNamespace());
		}
		FormattedTokensString = GEditor->GetEditorSubsystem<UNamingTokensEditorSubsystem>()->GetFormattedTokensStringForDisplay(MoveTemp(Args));
	}
	return FText::FromString(FormattedTokensString);
}

#undef LOCTEXT_NAMESPACE