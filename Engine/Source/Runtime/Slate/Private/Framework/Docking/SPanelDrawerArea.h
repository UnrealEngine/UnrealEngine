// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/CurveSequence.h"
#include "Widgets/SCompoundWidget.h"
#include "Application/ThrottleManager.h"

class SDockTab;

namespace UE::Slate::Private
{

struct FPanelDrawerSize
{
	float ContentSlotSize = 0.8f;
	float OpenPanelDrawerSize = 0.2f;
};

struct FPanelDrawerData
{
	FPanelDrawerSize Size;
	bool bIsOpen = false;
	TSharedPtr<SDockTab> HostedTab;
};

/**
 * A widget that hold the content where a panel drawer can be invoked.
 */
class SPanelDrawerArea : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPanelDrawerArea) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<SWidget>& InContent);

	virtual ~SPanelDrawerArea();

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void TogglePanel(TSharedPtr<SDockTab> InDockTab, bool bWithAnimation);

	void OpenPanel(bool bWithAnimation);
	void ClosePanel(bool bWithAnimation);

	bool IsOpen() const;
	bool IsHostingNomadTab() const;
	bool IsHostingTab(TSharedPtr<SDockTab> InDockTab) const;
	void SetHostedTab(TSharedPtr<SDockTab> InDockTab);
	TSharedPtr<SDockTab> GetHostedTab() const;

	const FPanelDrawerSize GetSize() const;
	void SetSize(const FPanelDrawerSize& InSize);

	FPanelDrawerData TakeOwnershipOfHostedTab(bool bWithAnimation);
	void TransferOwnershipOfHostedTab(FPanelDrawerData&& InDrawerData, bool bWithAnimation);

	FSimpleDelegate& GetOnExternalStateChanged();

private:
	void SetupAnimationLayout();

	void SetupOpenedLayout();
	void SetupClosedLayout();

	void OnContentSlotResized(float InContentSlotSize);
	void OnPanelDrawerResized(float InOpenPanelDrawerSize);

	float GetContentSlotSize() const;
	float GetPanelDrawerSize() const;

	void PlayAnimation(bool bIsOpening);
	EActiveTimerReturnType UpdateAnimation(const double InCurrentTime, const float InDeltaTime);
	void UpdateAnimatedSlideWidth();

	FOptionalSize GetAnimatedWidthOverrideForSpacer() const;
	FOptionalSize GetAnimatedWidthOverrideForPanelDrawer() const;
	EVisibility GetAnimatedSpacerVisibility() const;
	EVisibility GetAnimatedDrawerPanelVisibility() const;


	bool bIsOpen = false;

	FPanelDrawerSize Size;

	TSharedPtr<SWidget> AreaContent;
	TSharedPtr<SDockTab> HostedTab;


	// Animation Data
	bool bRequestedAnimation = false;
	FCurveSequence OpenCloseAnimation;
	FThrottleRequest AnimationThrottle;
	TSharedPtr<FActiveTimerHandle> OpenCloseTimer;

	float DesiredOpenWidth = 0.f;
	// The animated include also sliding in of the splitter handle
	float AnimatedSlideWidth = 0.f;

	FSimpleDelegate OnExternalStateChange;
};
}
