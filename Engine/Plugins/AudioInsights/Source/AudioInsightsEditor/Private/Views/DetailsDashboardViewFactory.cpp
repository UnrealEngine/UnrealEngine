// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/DetailsDashboardViewFactory.h"

#include "AudioInsightsDetailsSelectionManager.h"
#include "AudioInsightsStyle.h"
#include "IAudioInsightsModule.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	FName FDetailsDashboardViewFactory::GetName() const
	{
		return "Details";
	}

	FText FDetailsDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_DetailsTab_DisplayName", "Details");
	}

	EDefaultDashboardTabStack FDetailsDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::Log;
	}

	FSlateIcon FDetailsDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon.Details");
	}

	TSharedRef<SWidget> FDetailsDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		if (!DashboardWidget.IsValid())
		{
			DashboardWidget = CreateDetailsViewWidget();
		}

		if (!AssetSelectionChangedHandle.IsValid())
		{
			BindOnAssetChangedDelegate();
		}

		return DashboardWidget.ToSharedRef();
	}

	TSharedRef<SWidget> FDetailsDashboardViewFactory::CreateAssetHeaderWidget()
	{
		return SNew(SBox)
			.Padding(8.0f, 4.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SAssignNew(AssetIconImage, SImage)
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SAssignNew(AssetNameText, STextBlock)
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("DetailsView.ConstantTextBlockStyle"))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
			];
	}

	TSharedRef<SWidget> FDetailsDashboardViewFactory::CreateDetailsViewWidget()
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = true;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.bShowObjectLabel = false;

		DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

		DetailsViewWidget = SNew(SVerticalBox)
			.Visibility(EVisibility::Collapsed)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				CreateAssetHeaderWidget()
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				DetailsView->AsShared()
			];

		NoSelectionMessageWidget = SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AudioDashboard_Details_NoSelection", "Select an audio asset to view its properties."))
			];

		return SNew(SOverlay)
			+ SOverlay::Slot()
			[
				NoSelectionMessageWidget.ToSharedRef()
			]
			+ SOverlay::Slot()
			[
				DetailsViewWidget.ToSharedRef()
			];
	}

	void FDetailsDashboardViewFactory::BindOnAssetChangedDelegate()
	{
		FAudioInsightsDetailsSelectionManager& SelectionManager = IAudioInsightsModule::GetChecked().GetDetailsSelectionManager();
		AssetSelectionChangedHandle = SelectionManager.OnAssetSelectionChanged.AddSP(this, &FDetailsDashboardViewFactory::OnAssetSelectionChanged);

		const TWeakObjectPtr<UObject> CurrentAsset = SelectionManager.GetSelectedAsset();
		if (CurrentAsset.IsValid())
		{
			OnAssetSelectionChanged(CurrentAsset.Get());
		}
	}

	void FDetailsDashboardViewFactory::OnAssetSelectionChanged(const TObjectPtr<UObject> InAsset)
	{
		if (!DetailsView.IsValid() || !DetailsViewWidget.IsValid() || !NoSelectionMessageWidget.IsValid() || !DashboardWidget.IsValid() || !AssetIconImage.IsValid() || !AssetNameText.IsValid())
		{
			return;
		}

		if (InAsset)
		{
			DetailsView->SetObject(InAsset);

			AssetIconImage->SetImage(FSlateIconFinder::FindIconForClass(InAsset->GetClass()).GetIcon());
			AssetNameText->SetText(FText::FromName(InAsset->GetFName()));

			DetailsViewWidget->SetVisibility(EVisibility::Visible);
			NoSelectionMessageWidget->SetVisibility(EVisibility::Collapsed);
		}
		else
		{
			DetailsView->SetObject(nullptr);

			AssetIconImage->SetImage(nullptr);
			AssetNameText->SetText(FText::GetEmpty());

			DetailsViewWidget->SetVisibility(EVisibility::Collapsed);
			NoSelectionMessageWidget->SetVisibility(EVisibility::Visible);
		}
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
