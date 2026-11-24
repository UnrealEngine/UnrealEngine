// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTooltipWidget.h"

#include "VerseAssetUtils.h"
#include "VersePathKinds.h"

#include "AssetRegistry/AssetData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SRowToolTip.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTooltipWidget)

#define LOCTEXT_NAMESPACE "VerseTooltipWidget"

namespace VerseContentBrowser::Private
{
	static FSlateFontInfo GetEntryFont()
	{
		return FAppStyle::GetFontStyle("ContentBrowser.Tooltip.EntryFont");
	}

	/** Adds a "Key: Value" line, the same as in the default asset tooltip. The line is hidden while the value is empty */
	static void AddInfoLine(const TSharedRef<SVerticalBox>& InfoBox, const FText& Key, const TAttribute<FText>& Value)
	{
		InfoBox->AddSlot()
			.Padding(0.f, 0.f, 0.f, 6.f)
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([Value]()
				{
					return Value.Get().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
				})

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STextBlock)
					.Font(GetEntryFont())
					.Text(FText::Format(LOCTEXT("VerseTooltipKeyFormat", "{0}:"), Key))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(STextBlock)
					.Font(GetEntryFont())
					.ColorAndOpacity(FStyleColors::White)
					.Text(Value)
					.AutoWrapText(true)
					.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
				]
			];
	}

	static void AddInfoLine(const TSharedRef<SVerticalBox>& InfoBox, const FText& Key, const FString& Value)
	{
		AddInfoLine(InfoBox, Key, FText::FromString(Value));
	}

	static TSharedRef<SWidget> MakeHeader(const FString& Name, const FText& Subtitle)
	{
		const TSharedRef<SVerticalBox> Header = SNew(SVerticalBox);

		Header->AddSlot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("ContentBrowser.TileViewTooltip.NameFont"))
				.ColorAndOpacity(FStyleColors::White)
				.Text(FText::FromString(Name))
				.AutoWrapText(true)
				.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
			];

		if (!Subtitle.IsEmpty())
		{
			Header->AddSlot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Font(GetEntryFont())
					.ColorAndOpacity(FStyleColors::Foreground)
					.Text(Subtitle)
				];
		}

		return Header;
	}

	static TSharedRef<SWidget> MakeSeparator()
	{
		// The color of the tooltip outline, as in the default Content Browser tooltips
		return SNew(SSeparator)
			.Orientation(Orient_Horizontal)
			.Thickness(1.f)
			.ColorAndOpacity(FAppStyle::GetBrush("AssetThumbnail.Tooltip.Border")->OutlineSettings.Color)
			.SeparatorImage(FAppStyle::Get().GetBrush("WhiteBrush"));
	}

	static TSharedPtr<SWidget> MakeTooltip(const TSharedRef<SWidget>& Header, const TSharedRef<SVerticalBox>& InfoBox)
	{
		// The padding of the default Content Browser folder tooltip
		return SNew(SBox)
			.Padding(FMargin(12.f, 8.f, 12.f, 2.f))
			.MinDesiredWidth(180.f)
			.MaxDesiredWidth(360.f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 6.f)
				[
					Header
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 6.f)
				[
					MakeSeparator()
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					InfoBox
				]
			];
	}
} // namespace VerseContentBrowser::Private

void UVerseTooltipWidgetFactory::RegisterWidgetConstructors(
	UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FVerseTooltipWidgetConstructor>(
		DataStorageUi.FindPurpose(SRowToolTip::RowToolTipPurposeID),
		VerseContentBrowser::MakeFolderConditions() || VerseContentBrowser::MakeAssetConditions());
}

FVerseTooltipWidgetConstructor::FVerseTooltipWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseTooltipWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace VerseContentBrowser::Private;

	const TValueOrError<FName, UE::UnifiedError::FError> Name = GetVersePathName(*DataStorage, TargetRow);
	if (Name.HasError())
	{
		return nullptr;
	}

	FText Subtitle = VerseContentBrowser::GetVersePathKindText(*DataStorage, TargetRow);
	const TOptional<EVerseAccessLevel> ReadAccess =
		FindVersePathAccess(*DataStorage, TargetRow, EVersePathAccessSetting::Read).GetValueOr(TOptional<EVerseAccessLevel>());
	if (ReadAccess.IsSet())
	{
		const FText AccessLevel = StaticEnum<EVerseAccessLevel>()->GetDisplayNameTextByValue(static_cast<int64>(ReadAccess.GetValue()));
		Subtitle = FText::Format(LOCTEXT("AccessLevelAndKindFormat", "{0} {1}"), AccessLevel, Subtitle);
	}

	const TSharedRef<SVerticalBox> InfoBox = SNew(SVerticalBox);
	AddInfoLine(InfoBox, LOCTEXT("VersePath", "Verse Path"), GetVersePathStringForRow(*DataStorage, TargetRow).GetValueOr(FString()));

	// AssetPath is an attribute, because the asset of the row can be linked while the tooltip is open, for example during
	// the asset registry scan
	const TAttribute<FText> AssetPath = TAttribute<FText>::CreateLambda([DataStorage, TargetRow]()
	{
		return FText::FromString(VerseContentBrowser::FindVerseAssetData(*DataStorage, TargetRow).GetSoftObjectPath().ToString());
	});
	AddInfoLine(InfoBox, LOCTEXT("Asset", "Asset"), AssetPath);

	return MakeTooltip(MakeHeader(Name.GetValue().ToString(), Subtitle), InfoBox);
}

#undef LOCTEXT_NAMESPACE
