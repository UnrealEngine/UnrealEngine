// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/OutlinerActorDescWidget.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Widgets/Text/STextBlock.h"
#include "SceneOutlinerPublicTypes.h"
#include "TedsTableViewerUtils.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "ActorDesc/TedsActorDescColumns.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerActorDescWidget)

#define LOCTEXT_NAMESPACE "OutlinerActorDescWidget"


void UActorDescWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorageUi.RegisterWidgetFactory<FActorDescLabelWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementLabelColumn>() && TColumn<FActorDescTag>());
	
	DataStorageUi.RegisterWidgetFactory<FActorDescLabelWidgetConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FTypedElementLabelColumn>() && TColumn<FActorDescTag>());
}

FActorDescLabelWidgetConstructor::FActorDescLabelWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FActorDescLabelWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	
	FAttributeBinder Binder(TargetRow, DataStorage);
	
	const RowHandle OutlinerWidgetRowHandle = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);
	FAttributeBinder OutlinerWidgetRowBinder(OutlinerWidgetRowHandle, DataStorage);

	return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FSceneOutlinerDefaultTreeItemMetrics::IconPadding())
				[
					SNew(SBox)
					.WidthOverride(static_cast<float>(FSceneOutlinerDefaultTreeItemMetrics::IconSize()))
					.HeightOverride(static_cast<float>(FSceneOutlinerDefaultTreeItemMetrics::IconSize()))
					[
						SNew(SImage)
						.Image(TableViewerUtils::GetIconForRow(DataStorage, TargetRow))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(Binder.BindTextFormat(LOCTEXT("ActorDescLabel", 
								"{Name} (Unloaded)"))
								.Arg(TEXT("Name"), &FTypedElementLabelColumn::Label))
					.HighlightText(OutlinerWidgetRowBinder.BindData(&FHighlightTextColumn::HighlightText))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())

				];
		
}

#undef LOCTEXT_NAMESPACE // "OutlinerActorDescWidget"
