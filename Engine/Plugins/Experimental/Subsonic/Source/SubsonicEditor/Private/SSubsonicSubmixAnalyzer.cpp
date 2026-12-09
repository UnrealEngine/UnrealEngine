// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicSubmixAnalyzer.h"

#include "AssetRegistry/AssetData.h"
#include "PropertyCustomizationHelpers.h"
#include "Sound/SoundSubmix.h"
#include "Styling/AppStyle.h"
#include "SubsonicSubmixAnalyzerRack.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"


#define LOCTEXT_NAMESPACE "SubsonicSubmixAnalyzer"
namespace UE::Subsonic::Editor
{
	void SSubsonicSubmixAnalyzer::Construct(
		const FArguments& InArgs,
		const TSharedRef<FSubsonicSubmixAnalyzerRack>& InAnalyzerRack,
		const TSharedRef<SDockTab>& InOwnerTab,
		const FSpawnTabArgs& InSpawnTabArgs)
	{
		AnalyzerRackPtr = InAnalyzerRack;

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
				.Padding(4.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("SubmixLabel", "Submix"))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(SObjectPropertyEntryBox)
						.IsEnabled_Lambda([this]() { return AnalyzerRackPtr.IsValid(); })
						.AllowedClass(USoundSubmix::StaticClass())
						.ObjectPath(this, &SSubsonicSubmixAnalyzer::GetMonitoredSubmixPath)
						.OnObjectChanged(this, &SSubsonicSubmixAnalyzer::HandleSubmixChanged)
						.AllowClear(false)
						.DisplayThumbnail(false)
						.ToolTipText(LOCTEXT("SubmixTooltip", "The submix analyzed on the preview audio device."))
					]
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				InAnalyzerRack->MakeWidget(InOwnerTab, InSpawnTabArgs)
			]
		];
	}

	FString SSubsonicSubmixAnalyzer::GetMonitoredSubmixPath() const
	{
		const TSharedPtr<FSubsonicSubmixAnalyzerRack> AnalyzerRack = AnalyzerRackPtr.Pin();
		const USoundSubmix* SoundSubmix = AnalyzerRack.IsValid() ? AnalyzerRack->GetMonitoredSubmix() : nullptr;
		if (!SoundSubmix)
		{
			return FString();
		}

		return FSoftObjectPath(SoundSubmix).ToString();
	}

	void SSubsonicSubmixAnalyzer::HandleSubmixChanged(const FAssetData& InAssetData)
	{
		if (const TSharedPtr<FSubsonicSubmixAnalyzerRack> AnalyzerRack = AnalyzerRackPtr.Pin())
		{
			if (USoundSubmix* Asset = Cast<USoundSubmix>(InAssetData.GetAsset()))
			{
				AnalyzerRack->SetMonitoredSubmix(Asset);
				return;
			}

			AnalyzerRack->SetMonitoredSubmix(nullptr);
		}
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // SubsonicSubmixAnalyzer
