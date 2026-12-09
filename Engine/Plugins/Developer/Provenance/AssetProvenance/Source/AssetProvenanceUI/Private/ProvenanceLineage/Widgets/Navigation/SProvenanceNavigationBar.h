// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Input/Reply.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Navigation/SBreadcrumbTrail.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceNavigationViewModel;

/** Back and forward buttons, then the displayed path as clickable crumbs, root first. */
class SProvenanceNavigationBar : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SProvenanceNavigationBar) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel);

private:

	TSharedPtr<FProvenanceNavigationViewModel> NavigationViewModel;

	/** Crumb data is the crumb's index in FProvenanceNavigationViewModel::GetCrumbs. */
	TSharedPtr<SBreadcrumbTrail<int32>> BreadcrumbTrail;

	/** Whether a rebuild of the crumbs is scheduled for the next frame. */
	bool bIsRebuildPending = false;

	void RebuildCrumbs();

	void OnLocationChanged();

	EActiveTimerReturnType HandleRebuildTimer(double InCurrentTime, float InDeltaTime);

	/** The crumb's title, with a tooltip saying what clicking it does. */
	TSharedRef<SWidget> MakeCrumbContent(const int32& InCrumbIndex, const FTextBlockStyle* InTextStyle);

	void OnCrumbClicked(const int32& InCrumbIndex);

	FReply OnBackClicked();

	FReply OnForwardClicked();
};
}
