// Copyright Epic Games, Inc. All Rights Reserved.

#include "Framework/Docking/SPanelDrawerArea.h"

#include "Containers/Array.h"
#include "Layout/Geometry.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

namespace UE::Slate::Private
{
constexpr float SSplitterHandleWith = 5.f;
constexpr float AnimationLength = 0.15f;

void SPanelDrawerArea::Construct(const FArguments& InArgs, const TSharedRef<SWidget>& InContent)
{
	AreaContent = InContent;

	OpenCloseAnimation = FCurveSequence(0.f, AnimationLength, ECurveEaseFunction::QuadOut);

	// Add Restoring logic here
	SetupClosedLayout();
}

SPanelDrawerArea::~SPanelDrawerArea()
{
	FSlateThrottleManager::Get().LeaveResponsiveMode(AnimationThrottle);
}

void SPanelDrawerArea::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	// Compute the desired final size of the panel (Always cached to avoid issue jumping issue)
	DesiredOpenWidth = (AllottedGeometry.GetLocalSize().X - SSplitterHandleWith) * Size.OpenPanelDrawerSize / (Size.ContentSlotSize + Size.OpenPanelDrawerSize);

	if (OpenCloseAnimation.IsPlaying())
	{
		UpdateAnimatedSlideWidth();
	}
}

void SPanelDrawerArea::TogglePanel(TSharedPtr<SDockTab> InDockTab, bool bWithAnimation)
{
	HostedTab = InDockTab;
	if (bIsOpen)
	{
		ClosePanel(bWithAnimation);
	}
	else
	{
		if (HostedTab)
		{
			OpenPanel(bWithAnimation);
		}
	}
}

void SPanelDrawerArea::OpenPanel(bool bWithAnimation)
{
	if (bWithAnimation)
	{
		constexpr bool bIsOpening = true;
		PlayAnimation(bIsOpening);
	}
	else
	{
		SetupOpenedLayout();
	}

	if (!bIsOpen)
	{
		bIsOpen = true;
		OnExternalStateChange.ExecuteIfBound();
	}
}

void SPanelDrawerArea::ClosePanel(bool bWithAnimation)
{
	if (bWithAnimation)
	{
		constexpr bool bIsOpening = false;
		PlayAnimation(bIsOpening);
	}
	else
	{
		SetupClosedLayout();
	}

	if (bIsOpen)
	{
		bIsOpen = false;
		OnExternalStateChange.ExecuteIfBound();
	}
}

void SPanelDrawerArea::SetupAnimationLayout()
{
	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		+ SSplitter::Slot()
		.Value(bIsOpen ? 1.f : Size.ContentSlotSize)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				// Add Clipping for content that isn't responsive to dynamic sizes
				SNew(SBox)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.Clipping(EWidgetClipping::OnDemand)
				[
					AreaContent.ToSharedRef()
				]
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.VAlign(VAlign_Fill)
				.HAlign(HAlign_Right)
				.WidthOverride(this, &SPanelDrawerArea::GetAnimatedWidthOverrideForSpacer)
				.Visibility(this, &SPanelDrawerArea::GetAnimatedSpacerVisibility)
			]
		]
		+ SSplitter::Slot()
		.Value(bIsOpen ? 0.0f : Size.OpenPanelDrawerSize)
		.SizeRule(SSplitter::ESizeRule::SizeToContent)
		[
			SNew(SBox)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Fill)
			.WidthOverride(this, &SPanelDrawerArea::GetAnimatedWidthOverrideForPanelDrawer)
			.Visibility(this, &SPanelDrawerArea::GetAnimatedDrawerPanelVisibility)
			[
				SNew(SConstraintCanvas)
				+ SConstraintCanvas::Slot()
				.Anchors(FAnchors(0.f, 0.f, 0.f, 1.f))
				.Offset(FMargin(0.f, 0.f, DesiredOpenWidth, 0.f))
				.Alignment(FVector2D(0.f, 0.f))
				[
					HostedTab ? HostedTab->GetContent() : SNullWidget::NullWidget
				]
			]
		]
	];
}

void SPanelDrawerArea::SetupClosedLayout()
{
	ChildSlot
	[
		AreaContent.ToSharedRef()
	];
}

void SPanelDrawerArea::SetupOpenedLayout()
{
	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Horizontal)
		+ SSplitter::Slot()
		.OnSlotResized(this, &SPanelDrawerArea::OnContentSlotResized)
		.Value(this, &SPanelDrawerArea::GetContentSlotSize)
		[
			// Add Clipping for content that isn't responsive to dynamic sizes
			SNew(SBox)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Clipping(EWidgetClipping::OnDemand)
			[
				AreaContent.ToSharedRef()
			]
		]
		+ SSplitter::Slot()
		.OnSlotResized(this, &SPanelDrawerArea::OnPanelDrawerResized)
		.Value(this, &SPanelDrawerArea::GetPanelDrawerSize)
		[
			HostedTab ? HostedTab->GetContent() : SNullWidget::NullWidget
		]
	];
}

void SPanelDrawerArea::OnContentSlotResized(float InContentSlotSize)
{
	Size.ContentSlotSize = InContentSlotSize;
}

void SPanelDrawerArea::OnPanelDrawerResized(float InOpenPanelDrawerSize)
{
	Size.OpenPanelDrawerSize = InOpenPanelDrawerSize;
}

float SPanelDrawerArea::GetContentSlotSize() const
{
	return Size.ContentSlotSize;
}

float SPanelDrawerArea::GetPanelDrawerSize() const
{
	return Size.OpenPanelDrawerSize;
}

void SPanelDrawerArea::PlayAnimation(bool bIsOpening)
{
	if (OpenCloseAnimation.IsPlaying())
	{
		OpenCloseAnimation.PlayRelative(AsShared(), bIsOpening);
	}
	else
	{
		constexpr bool bIsLooped = false;
		constexpr float StartTime = 0.f;
		constexpr bool bRequireActiveTimer = false;
		if (bIsOpening)
		{
			OpenCloseAnimation.Play(AsShared(), bIsLooped, StartTime, bRequireActiveTimer);
		}
		else
		{
			OpenCloseAnimation.PlayReverse(AsShared(), bIsLooped, StartTime, bRequireActiveTimer);
		}

		UpdateAnimatedSlideWidth();
		SetupAnimationLayout();
		AnimationThrottle = FSlateThrottleManager::Get().EnterResponsiveMode();
		OpenCloseTimer = RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SPanelDrawerArea::UpdateAnimation));
	}
}

EActiveTimerReturnType SPanelDrawerArea::UpdateAnimation(const double InCurrentTime, const float InDeltaTime)
{
	if (!OpenCloseAnimation.IsPlaying())
	{
		if (bIsOpen)
		{
			SetupOpenedLayout();
		}
		else
		{
			SetupClosedLayout();
		}

		FSlateThrottleManager::Get().LeaveResponsiveMode(AnimationThrottle);
		OpenCloseTimer.Reset();

		return EActiveTimerReturnType::Stop;
	}

	return EActiveTimerReturnType::Continue;
}

void SPanelDrawerArea::UpdateAnimatedSlideWidth()
{
	AnimatedSlideWidth = FMath::Lerp(0.f, DesiredOpenWidth + SSplitterHandleWith, OpenCloseAnimation.GetLerp());
}

FOptionalSize SPanelDrawerArea::GetAnimatedWidthOverrideForSpacer() const
{
	return FMath::Min(5.f, AnimatedSlideWidth);
}

FOptionalSize SPanelDrawerArea::GetAnimatedWidthOverrideForPanelDrawer() const
{
	return FMath::Max(0.f, AnimatedSlideWidth - 5.f);
}

EVisibility SPanelDrawerArea::GetAnimatedSpacerVisibility() const
{
	return AnimatedSlideWidth >= 5.f ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SPanelDrawerArea::GetAnimatedDrawerPanelVisibility() const
{
	return AnimatedSlideWidth < 5.f ? EVisibility::Collapsed : EVisibility::Visible;
}

bool SPanelDrawerArea::IsOpen() const
{
	return bIsOpen;
}

bool SPanelDrawerArea::IsHostingTab(TSharedPtr<SDockTab> InDockTab) const
{
	return InDockTab == HostedTab;
}

void SPanelDrawerArea::SetHostedTab(TSharedPtr<SDockTab> InDockTab)
{
	HostedTab = InDockTab;
}

TSharedPtr<SDockTab> SPanelDrawerArea::GetHostedTab() const
{
	return HostedTab;
}

const FPanelDrawerSize SPanelDrawerArea::GetSize() const
{
	return Size;
}

void SPanelDrawerArea::SetSize(const FPanelDrawerSize& InSize)
{
	Size = InSize;
}

FPanelDrawerData SPanelDrawerArea::TakeOwnershipOfHostedTab(bool bWithAnimation)
{
	FPanelDrawerData HostedData{ Size, bIsOpen, MoveTemp(HostedTab) };
	if (bIsOpen)
	{
		ClosePanel(bWithAnimation);
	}
	return HostedData;
}

void SPanelDrawerArea::TransferOwnershipOfHostedTab(FPanelDrawerData&& InDrawerData, bool bWithAnimation)
{
	Size = InDrawerData.Size;
	HostedTab = MoveTemp(InDrawerData.HostedTab);

	if (InDrawerData.bIsOpen)
	{
		OpenPanel(bWithAnimation);

	}
}

FSimpleDelegate& SPanelDrawerArea::GetOnExternalStateChanged()
{
	return OnExternalStateChange;
}

bool SPanelDrawerArea::IsHostingNomadTab() const
{
	if (HostedTab)
	{
		return HostedTab->GetTabRole() == ETabRole::NomadTab;
	}

	return false;
}

}
