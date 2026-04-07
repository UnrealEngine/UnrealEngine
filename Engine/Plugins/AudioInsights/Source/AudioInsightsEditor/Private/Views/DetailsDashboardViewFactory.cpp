// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/DetailsDashboardViewFactory.h"

#include "AudioInsightsDetailsSelectionManager.h"
#include "AudioInsightsStyle.h"
#include "IAudioInsightsModule.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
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

	TSharedRef<SWidget> FDetailsDashboardViewFactory::MakeWidget(const TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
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

	TSharedPtr<SWidget> FDetailsDashboardViewFactory::CreateDetailsViewWidget()
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = true;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.bShowObjectLabel = true;

		DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

		DetailsViewWidget = DetailsView->AsShared();
		DetailsViewWidget->SetVisibility(EVisibility::Collapsed);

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
		if (!DetailsView.IsValid() || !DetailsViewWidget.IsValid() || !NoSelectionMessageWidget.IsValid() || !DashboardWidget.IsValid())
		{
			return;
		}

		if (InAsset)
		{
			DetailsView->SetObject(InAsset);
			DetailsViewWidget->SetVisibility(EVisibility::Visible);
			NoSelectionMessageWidget->SetVisibility(EVisibility::Collapsed);
		}
		else
		{
			DetailsView->SetObject(nullptr);
			DetailsViewWidget->SetVisibility(EVisibility::Collapsed);
			NoSelectionMessageWidget->SetVisibility(EVisibility::Visible);
		}
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
