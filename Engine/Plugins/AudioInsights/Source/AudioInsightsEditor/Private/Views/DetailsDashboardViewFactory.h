// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"
#include "Views/DashboardViewFactory.h"
#include "Widgets/SWidget.h"

class IDetailsView;
class SImage;
class STextBlock;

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
		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

	private:
		TSharedRef<SWidget> CreateAssetHeaderWidget();
		TSharedRef<SWidget> CreateDetailsViewWidget();
		void BindOnAssetChangedDelegate();

		void OnAssetSelectionChanged(const TObjectPtr<UObject> InAsset);

		TSharedPtr<IDetailsView> DetailsView;
		TSharedPtr<SWidget> DetailsViewWidget;
		TSharedPtr<SWidget> NoSelectionMessageWidget;
		TSharedPtr<SWidget> DashboardWidget;

		TSharedPtr<SImage> AssetIconImage;
		TSharedPtr<STextBlock> AssetNameText;

		FDelegateHandle AssetSelectionChangedHandle;
	};
} // namespace UE::Audio::Insights
