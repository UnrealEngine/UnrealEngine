// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorLegacyBodyToolCustomizations.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Input/SSlider.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

/**
 * Thumbnail tile for a body type in the body detail customization.
 */
class SMetaHumanLegacyBodyTile : public STableRow<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanLegacyBodyTile) {}
		SLATE_ARGUMENT(TSharedPtr<FMetaHumanCharacterLegacyBodyType>, Item)
	SLATE_END_ARGS()

	static TSharedRef<ITableRow> BuildTile(TSharedPtr<FMetaHumanCharacterLegacyBodyType> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		if (!ensure(Item.IsValid()))
		{
			return SNew(STableRow<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>, OwnerTable);
		}

		return SNew(SMetaHumanLegacyBodyTile, OwnerTable).Item(Item);
	}

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
	{
		check(InArgs._Item.IsValid());

		Item = InArgs._Item;

		STableRow::Construct(
			STableRow::FArguments()
			.Style(FAppStyle::Get(), "ProjectBrowser.TableRow")
			.Padding(2.0f)
			.Content()
			[
				SNew(SBorder)
				.Padding(FMargin(0.0f, 0.0f, 5.0f, 5.0f))
				.BorderImage(FAppStyle::Get().GetBrush("ProjectBrowser.ProjectTile.DropShadow"))
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SBox)
						.WidthOverride(128)
						.HeightOverride(128)
						[
							SNew(SBorder)
							.Padding(FMargin(0))
							.BorderImage(FAppStyle::Get().GetBrush("ProjectBrowser.ProjectTile.ThumbnailAreaBackground"))
							.HAlign(HAlign_Fill)
							.VAlign(VAlign_Fill)
							[
								SNew(SImage)
								.Image_Lambda([this]()
								{
									return Item->ThumbnailBrush;
								})
							]
						]
					]
					+ SOverlay::Slot()
					[
						SNew(SImage)
						.Visibility(EVisibility::HitTestInvisible)
						.Image(this, &SMetaHumanLegacyBodyTile::GetSelectionOutlineBrush)
					]
				]
			],
			OwnerTable
		);
	}

	TSharedPtr <FMetaHumanCharacterLegacyBodyType> Item;

private:
	const FSlateBrush* GetSelectionOutlineBrush() const
	{
		const bool bIsSelected = IsSelected();
		const bool bIsTileHovered = IsHovered();

		if (bIsSelected && bIsTileHovered)
		{
			static const FName SelectedHover("ProjectBrowser.ProjectTile.SelectedHoverBorder");
			return FAppStyle::Get().GetBrush(SelectedHover);
		}
		else if (bIsSelected)
		{
			static const FName Selected("ProjectBrowser.ProjectTile.SelectedBorder");
			return FAppStyle::Get().GetBrush(Selected);
		}
		else if (bIsTileHovered)
		{
			static const FName Hovered("ProjectBrowser.ProjectTile.HoverBorder");
			return FAppStyle::Get().GetBrush(Hovered);
		}

		return FStyleDefaults::GetNoBrush();
	}
};

FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization()
{
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_med_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_med_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_med_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_med_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_med_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_med_unw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_srt_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_srt_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_srt_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_srt_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_srt_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_srt_unw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_tal_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_tal_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_tal_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_tal_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::f_tal_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.f_tal_unw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_med_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_med_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_med_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_med_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_med_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_med_unw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_srt_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_srt_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_srt_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_srt_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_srt_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_srt_unw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_tal_nrw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_tal_nrw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_tal_ovw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_tal_ovw"))));
	BodyTypes.Emplace(MakeShareable(new FMetaHumanCharacterLegacyBodyType(EMetaHumanBodyType::m_tal_unw, FMetaHumanCharacterEditorStyle::Get().GetBrush("Legacy.Body.m_tal_unw"))));
}

TSharedRef<IDetailCustomization> FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization>();
}

void FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	IDetailCategoryBuilder& BodyCategoryBuilder = InDetailBuilder.EditCategory(TEXT("LegacyBody"));

	UMetaHumanCharacterEditorLegacyBodyToolProperties* LegacyBodyProperties;
	if (!InDetailBuilder.GetSelectedObjects().IsEmpty())
	{
		LegacyBodyProperties = Cast<UMetaHumanCharacterEditorLegacyBodyToolProperties>(InDetailBuilder.GetSelectedObjects()[0].Get());
	}
	else
	{
		return;
	}

	BodyCategoryBuilder
	.AddCustomRow(LOCTEXT("Detail_Height", "Height"))
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(LOCTEXT("Detail_Height", "Height"))
	]
	.ValueContent()
	[
		SNew(SSlider)
		.MinValue(0)
		.MaxValue(2)
		.StepSize(1)
		.MouseUsesStep(true)
		.Style(&FAppStyle::Get().GetWidgetStyle<FSliderStyle>("AnimBlueprint.AssetPlayerSlider"))
		.Value_Lambda([LegacyBodyProperties]
		{
			return LegacyBodyProperties != nullptr ? LegacyBodyProperties->GetHeightIndex() : 1;
		})
		.OnValueChanged_Lambda([this, LegacyBodyProperties](float NewHeight)
		{
			if (LegacyBodyProperties)
			{
				LegacyBodyProperties->Height = EMetaHumanCharacterLegacyBodyToolHeight(NewHeight);
				this->UpdateSubRangeByHeight(LegacyBodyProperties);
			}
		})
	];

	BodyTypeSubRangeByHeight = GetBodyTypeSubRangeByHeight(BodyTypes, LegacyBodyProperties->GetHeightIndex());

	// Build out the body selection tile UI.
	InDetailBuilder.EditCategory("LegacyBody")
	.AddCustomRow(LOCTEXT("Detail_BodyType", "Body Type"))
	.WholeRowContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.Padding(FMargin(0, 8, 0, 0))
		[
			SAssignNew(TileWidget, STileView<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>)
			.ListItemsSource(&BodyTypeSubRangeByHeight)
			.SelectionMode(ESelectionMode::Single)
			.ClearSelectionOnClick(false)
			.ItemAlignment(EListItemAlignment::LeftAligned)
			.OnGenerateTile_Static(&SMetaHumanLegacyBodyTile::BuildTile)
			.ItemHeight(137)
			.ItemWidth(137)
			.ScrollbarVisibility(EVisibility::Visible)
			.OnMouseButtonClick_Lambda([LegacyBodyProperties](TSharedPtr<FMetaHumanCharacterLegacyBodyType> BodyType)
			{
				if (LegacyBodyProperties)
				{
					UMetaHumanCharacterEditorLegacyBodyToolProperties::SetPropertiesFromMetaHumanBodyType(BodyType->MetaHumanBodyType, LegacyBodyProperties);
				}
			})
		]
	];

	// Initially select the tile corresponding to the chosen body type.
	if (LegacyBodyProperties)
	{
		EMetaHumanBodyType MetaHumanBodyType = UMetaHumanCharacterEditorLegacyBodyToolProperties::GetMetaHumanBodyType(LegacyBodyProperties);

		for (const TSharedPtr<FMetaHumanCharacterLegacyBodyType>& BodyType : BodyTypeSubRangeByHeight)
		{
			if (BodyType->MetaHumanBodyType == MetaHumanBodyType)
			{
				TileWidget->SetSelection(BodyType);
				break;
			}
		}
	}

	TSharedRef<IPropertyHandle> HeightProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorLegacyBodyToolProperties, Height));
	TSharedRef<IPropertyHandle> BodyTypeProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorLegacyBodyToolProperties, BodyType));
	HeightProperty->MarkHiddenByCustomization();
	BodyTypeProperty->MarkHiddenByCustomization();
}

void FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::UpdateSubRangeByHeight(UMetaHumanCharacterEditorLegacyBodyToolProperties* LegacyBodyProperties)
{
	// Select the thumbnail in the new subrange based on the previously selected index, if any
	if (LegacyBodyProperties)
	{
		BodyTypeSubRangeByHeight = GetBodyTypeSubRangeByHeight(BodyTypes, LegacyBodyProperties->GetHeightIndex());

		EMetaHumanBodyType MetaHumanBodyType = UMetaHumanCharacterEditorLegacyBodyToolProperties::GetMetaHumanBodyType(LegacyBodyProperties);
		
		for (const TSharedPtr<FMetaHumanCharacterLegacyBodyType>& BodyType : BodyTypeSubRangeByHeight)
		{
			if (BodyType->MetaHumanBodyType == MetaHumanBodyType)
			{
				TileWidget->SetSelection(BodyType);
				break;
			}
		}
	}
	TileWidget->RequestListRefresh();
}

TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>> FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::GetBodyTypeSubRangeByHeight(TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>>& BodyTypesFullRange, int32 Height)
{
	//the height of the characters in the thumbnails should change on slider move
	//prepare a subset of 6 of 18 in the thumbnails array to generate the UI for those chosen by the height slider
	check(BodyTypesFullRange.Num() == 18);

	TArray<TSharedPtr<FMetaHumanCharacterLegacyBodyType>> BodyTypeSubRange;

	// Order tiles by unw, med, ovw
	// Loop unw - start index 2
	for (int32 BodyTypeIndex = 2; BodyTypeIndex < BodyTypesFullRange.Num(); BodyTypeIndex += 3)
	{
		if (Height == UMetaHumanCharacterEditorLegacyBodyToolProperties::GetHeightFromMetaHumanBodyType(EMetaHumanBodyType(BodyTypeIndex)))
		{
			BodyTypeSubRange.Add(BodyTypesFullRange[BodyTypeIndex]);
		}
	}
	
	// Loop med - start index 0
	for (int32 BodyTypeIndex = 0; BodyTypeIndex < BodyTypesFullRange.Num(); BodyTypeIndex += 3)
	{
		if (Height == UMetaHumanCharacterEditorLegacyBodyToolProperties::GetHeightFromMetaHumanBodyType(EMetaHumanBodyType(BodyTypeIndex)))
		{
			BodyTypeSubRange.Add(BodyTypesFullRange[BodyTypeIndex]);
		}
	}

	// Loop ovw - start index 1
	for (int32 BodyTypeIndex = 1; BodyTypeIndex < BodyTypesFullRange.Num(); BodyTypeIndex += 3)
	{
		if (Height == UMetaHumanCharacterEditorLegacyBodyToolProperties::GetHeightFromMetaHumanBodyType(EMetaHumanBodyType(BodyTypeIndex)))
		{
			BodyTypeSubRange.Add(BodyTypesFullRange[BodyTypeIndex]);
		}
	}

	return BodyTypeSubRange;
}

#undef LOCTEXT_NAMESPACE