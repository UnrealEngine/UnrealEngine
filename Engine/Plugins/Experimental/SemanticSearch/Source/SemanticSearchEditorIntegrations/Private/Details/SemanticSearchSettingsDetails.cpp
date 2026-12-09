// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Details/SemanticSearchSettingsDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "IPropertyUtilities.h"
#include "ISemanticSearchModule.h"
#include "PropertyHandle.h"
#include "Settings/SemanticSearchSettings.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SemanticSearchSettingsDetails"

namespace UE::SemanticSearch
{

namespace
{
	// At least one non-empty line is required; beyond MaxVisibleLines the box stops
	// growing and becomes scrollable instead of pushing the rest of the panel down.
	constexpr int32 MinAudioExclusionRegexLines = 1;
	constexpr int32 MaxVisibleAudioExclusionRegexLines = 10;

	float ComputeMaxVisibleTextBoxHeight()
	{
		const FSlateFontInfo Font = FAppStyle::GetFontStyle("PropertyWindow.NormalFont");
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return FontMeasure->GetMaxCharacterHeight(Font) * MaxVisibleAudioExclusionRegexLines + 8.0f;
	}
}

FSemanticSearchSettingsDetails::~FSemanticSearchSettingsDetails()
{
	ISemanticSearchModule::OnEnabledChanged().Remove(EnabledChangedHandle);
}

TSharedRef<IDetailCustomization> FSemanticSearchSettingsDetails::MakeInstance()
{
	return MakeShared<FSemanticSearchSettingsDetails>();
}

void FSemanticSearchSettingsDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	ISemanticSearchModule::OnEnabledChanged().Remove(EnabledChangedHandle);
	EnabledChangedHandle = ISemanticSearchModule::OnEnabledChanged().AddSP(
		DetailBuilder.GetPropertyUtilities(), &IPropertyUtilities::RequestForceRefresh);

	if (!ISemanticSearchModule::IsEnabled())
	{
		TArray<FName> CategoryNames;
		DetailBuilder.GetCategoryNames(CategoryNames);
		for (FName CategoryName : CategoryNames)
		{
			DetailBuilder.HideCategory(CategoryName);
		}

		const FText DisabledText = LOCTEXT("FeatureDisabled", "Semantic search is disabled");
		DetailBuilder.EditCategory("SemanticSearchStatus", LOCTEXT("StatusCategory", "Semantic Search"))
			.AddCustomRow(DisabledText)
			.WholeRowContent()
			[
				SNew(STextBlock)
				.Text(DisabledText)
			];
		return;
	}

	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);

	TWeakObjectPtr<USemanticSearchSettings> Settings = Objects.Num() == 1
		? Cast<USemanticSearchSettings>(Objects[0].Get())
		: nullptr;

	if (!Settings.IsValid())
	{
		return;
	}

	TSharedRef<IPropertyHandle> AudioRegexSourceHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(USemanticSearchSettings, AudioExclusionRegexSource));
	TSharedRef<IPropertyHandle> AudioRegexPatternHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(USemanticSearchSettings, AudioExclusionRegexPattern));
	DetailBuilder.HideProperty(AudioRegexSourceHandle);
	DetailBuilder.HideProperty(AudioRegexPatternHandle);

	IDetailCategoryBuilder& AudioCategory = DetailBuilder.EditCategory("Indexing|AudioExclusion");
	AudioCategory.AddProperty(AudioRegexSourceHandle);
	AudioCategory.AddCustomRow(LOCTEXT("AudioExclusionRegexRowFilter", "Regex Pattern"))
		.NameContent()
		[
			AudioRegexPatternHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(400.0f)
		[
			SNew(SBox)
			.MaxDesiredHeight(ComputeMaxVisibleTextBoxHeight())
			[
				SNew(SMultiLineEditableTextBox)
				.IsReadOnly_Lambda([Settings]()
				{
					return !Settings.IsValid() || Settings->AudioExclusionRegexSource != ESemanticSearchAudioRegexSource::Custom;
				})
				.Text_Lambda([Settings]() -> FText
				{
					if (!Settings.IsValid())
					{
						return FText::GetEmpty();
					}
					return FText::FromString(Settings->AudioExclusionRegexSource == ESemanticSearchAudioRegexSource::Custom
						? Settings->AudioExclusionRegexPattern
						: USemanticSearchSettings::GetDefaultAudioExclusionRegex());
				})
				.OnVerifyTextChanged_Lambda([](const FText& NewText, FText& OutErrorMessage)
				{
					TArray<FString> Lines;
					NewText.ToString().ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);
					if (Lines.Num() < MinAudioExclusionRegexLines)
					{
						OutErrorMessage = FText::Format(
							LOCTEXT("TooFewLines", "Must have at least {0} line(s)."),
							MinAudioExclusionRegexLines);
						return false;
					}
					return true;
				})
				.OnTextCommitted_Lambda([AudioRegexPatternHandle](const FText& NewText, ETextCommit::Type)
				{
					AudioRegexPatternHandle->SetValue(NewText.ToString());
				})
			]
		];
}

}

#undef LOCTEXT_NAMESPACE
