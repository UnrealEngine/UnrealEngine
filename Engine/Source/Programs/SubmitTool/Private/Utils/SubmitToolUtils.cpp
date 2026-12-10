// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolUtils.h"

#include "Misc/Paths.h"
#include "Logging/SubmitToolLog.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Framework/Application/SlateApplication.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <ShlObj.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#define LOCTEXT_NAMESPACE "FSubmitToolUtils"

TMap<FString, TMap<bool, TSet<FString>>> FSubmitToolUtils::HierarchyWildcardsCache;

void FSubmitToolUtils::EnsureWindowIsInView(TSharedRef<SWindow> InWindow, bool bSingleWindow)
{
	const FDeprecateSlateVector2D WinPos = InWindow->GetPositionInScreen();
	const FDeprecateSlateVector2D WinSize = InWindow->GetSizeInScreen();

	FDisplayMetrics DisplayMetrics;
	FSlateApplicationBase::Get().GetCachedDisplayMetrics(DisplayMetrics);

	FPlatformRect Area = DisplayMetrics.VirtualDisplayRect;
	if (bSingleWindow)
	{
		// The monitor under the window's centre, or the nearest one when the centre is off every monitor.
		Area = DisplayMetrics.PrimaryDisplayWorkAreaRect;
		const double CenterX = WinPos.X + WinSize.X * 0.5;
		const double CenterY = WinPos.Y + WinSize.Y * 0.5;
		double BestDistanceSquared = TNumericLimits<double>::Max();
		for (const FMonitorInfo& Monitor : DisplayMetrics.MonitorInfo)
		{
			const FPlatformRect& WorkArea = Monitor.WorkArea;
			const double DeltaX = CenterX - FMath::Clamp<double>(CenterX, WorkArea.Left, WorkArea.Right);
			const double DeltaY = CenterY - FMath::Clamp<double>(CenterY, WorkArea.Top, WorkArea.Bottom);
			const double DistanceSquared = DeltaX * DeltaX + DeltaY * DeltaY;
			if (DistanceSquared < BestDistanceSquared)
			{
				BestDistanceSquared = DistanceSquared;
				Area = WorkArea;
			}
		}
	}

	// Clamp the whole window, not just its corner; when it is larger than the area, keep the top-left visible.
	FDeprecateSlateVector2D ClampedPosition;
	ClampedPosition.X = FMath::Max<double>(Area.Left, FMath::Min<double>(WinPos.X, Area.Right - WinSize.X));
	ClampedPosition.Y = FMath::Max<double>(Area.Top, FMath::Min<double>(WinPos.Y, Area.Bottom - WinSize.Y));
	if (ClampedPosition != WinPos)
	{
		InWindow->MoveWindowTo(ClampedPosition);
	}
}

TSharedRef<SHorizontalBox> FSubmitToolUtils::BuildUserPrefCheckboxUI(bool& InUserPrefOption, const FText&& InText)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
				.IsChecked_Lambda([&InUserPrefOption]() { return InUserPrefOption ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([&InUserPrefOption](ECheckBoxState InNewState)
					{
						InUserPrefOption = InNewState == ECheckBoxState::Checked;
					})
		]
	+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
				.IsFocusable(false)
				.OnClicked_Lambda([&InUserPrefOption, MoveTemp(InText)]() { InUserPrefOption = !InUserPrefOption; return FReply::Handled(); })
				[
					SNew(STextBlock)
						.Justification(ETextJustify::Left)
						.MinDesiredWidth(60)
						.Text(InText)
				]
		];
}

#undef LOCTEXT_NAMESPACE
