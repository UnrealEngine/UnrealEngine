// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"
#include "Views/DashboardViewFactory.h"
#include "Widgets/SWidget.h"

class IDetailsView;

namespace UE::Audio::Insights
{
	class FDetailsDashboardViewFactory final : public IDashboardViewFactory, public TSharedFromThis<FDetailsDashboardViewFactory>
	{
	public:
		FDetailsDashboardViewFactory() = default;
		~FDetailsDashboardViewFactory() = default;

		virtual FName GetName() const override;
		virtual FText GetDisplayName() const override;
		virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual TSharedRef<SWidget> MakeWidget(const TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	private:
		TSharedPtr<SWidget> CreateDetailsViewWidget();
		void BindOnAssetChangedDelegate();

		void OnAssetSelectionChanged(const TObjectPtr<UObject> InAsset);

		TSharedPtr<IDetailsView> DetailsView;
		TSharedPtr<SWidget> DetailsViewWidget;
		TSharedPtr<SWidget> NoSelectionMessageWidget;
		TSharedPtr<SWidget> DashboardWidget;

		FDelegateHandle AssetSelectionChangedHandle;
	};
} // namespace UE::Audio::Insights
