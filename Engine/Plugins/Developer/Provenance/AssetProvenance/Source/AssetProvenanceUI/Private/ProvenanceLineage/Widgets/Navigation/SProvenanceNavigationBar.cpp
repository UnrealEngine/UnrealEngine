// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/Navigation/SProvenanceNavigationBar.h"

#include "Internationalization/Internationalization.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceStyle.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceNavigation"

namespace UE::AssetProvenanceUI::SProvenanceNavigationBarDetail
{
static TSharedRef<SButton> MakeArrowButton(const FSlateBrush* InIcon)
{
	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(FProvenanceStyle::Get().GetMargin("ProvenanceLineage.Navigation.ArrowPadding"))
		[
			SNew(SImage)
			.Image(InIcon)
			.ColorAndOpacity(FSlateColor::UseForeground())
		];
}

/** Returns InTitle with every line break replaced by a space, as MiddleEllipsis does not apply to multiline text. */
static FText MakeSingleLine(const FText& InTitle)
{
	FString SingleLine = InTitle.ToString().Replace(TEXT("\r\n"), TEXT(" "));
	SingleLine.ReplaceCharInline(TEXT('\n'), TEXT(' '));
	SingleLine.ReplaceCharInline(TEXT('\r'), TEXT(' '));
	return FText::FromString(MoveTemp(SingleLine));
}
}

namespace UE::AssetProvenanceUI
{
void SProvenanceNavigationBar::Construct(const FArguments& InArgs, const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel)
{
	using namespace SProvenanceNavigationBarDetail;

	NavigationViewModel = InNavigationViewModel;

	const FProvenanceStyle& Style = FProvenanceStyle::Get();

	const TSharedRef<FProvenanceNavigationViewModel> ViewModel = NavigationViewModel.ToSharedRef();

	const TSharedRef<SButton> BackButton = MakeArrowButton(FAppStyle::GetBrush("Icons.ArrowLeft"));
	BackButton->SetEnabled(TAttribute<bool>::Create(
		TAttribute<bool>::FGetter::CreateSP(ViewModel, &FProvenanceNavigationViewModel::CanGoBack)));
	BackButton->SetToolTipText(TAttribute<FText>::Create(
		TAttribute<FText>::FGetter::CreateSP(ViewModel, &FProvenanceNavigationViewModel::GetBackTooltip)));
	BackButton->SetOnClicked(FOnClicked::CreateSP(this, &SProvenanceNavigationBar::OnBackClicked));

	const TSharedRef<SButton> ForwardButton = MakeArrowButton(FAppStyle::GetBrush("Icons.ArrowRight"));
	ForwardButton->SetEnabled(TAttribute<bool>::Create(
		TAttribute<bool>::FGetter::CreateSP(ViewModel, &FProvenanceNavigationViewModel::CanGoForward)));
	ForwardButton->SetToolTipText(TAttribute<FText>::Create(
		TAttribute<FText>::FGetter::CreateSP(ViewModel, &FProvenanceNavigationViewModel::GetForwardTooltip)));
	ForwardButton->SetOnClicked(FOnClicked::CreateSP(this, &SProvenanceNavigationBar::OnForwardClicked));

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("ProvenanceLineage.Navigation.Background"))
		.Padding(Style.GetMargin("ProvenanceLineage.Navigation.Padding"))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				BackButton
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				ForwardButton
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(Style.GetMargin("ProvenanceLineage.Navigation.TrailPadding"))
			[
				SAssignNew(BreadcrumbTrail, SBreadcrumbTrail<int32>)
				.PersistentBreadcrumbs(true)
				.ShowLeadingDelimiter(false)
				.OnCrumbClicked(this, &SProvenanceNavigationBar::OnCrumbClicked)
				.GetCrumbButtonContent(this, &SProvenanceNavigationBar::MakeCrumbContent)
			]
		]
	];

	RebuildCrumbs();
	NavigationViewModel->OnLocationChanged().AddSP(this, &SProvenanceNavigationBar::OnLocationChanged);
}

void SProvenanceNavigationBar::RebuildCrumbs()
{
	BreadcrumbTrail->ClearCrumbs();

	const TConstArrayView<FProvenanceCrumb> Crumbs = NavigationViewModel->GetCrumbs();
	for (int32 CrumbIndex = 0; CrumbIndex < Crumbs.Num(); ++CrumbIndex)
	{
		BreadcrumbTrail->PushCrumb(Crumbs[CrumbIndex].Title, CrumbIndex);
	}
}

void SProvenanceNavigationBar::OnLocationChanged()
{
	// Deferred to the next frame: the change usually comes from clicking one of the crumbs being replaced.
	if (bIsRebuildPending)
	{
		return;
	}

	bIsRebuildPending = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SProvenanceNavigationBar::HandleRebuildTimer));
}

EActiveTimerReturnType SProvenanceNavigationBar::HandleRebuildTimer(double InCurrentTime, float InDeltaTime)
{
	bIsRebuildPending = false;
	RebuildCrumbs();
	return EActiveTimerReturnType::Stop;
}

TSharedRef<SWidget> SProvenanceNavigationBar::MakeCrumbContent(const int32& InCrumbIndex, const FTextBlockStyle* InTextStyle)
{
	const TConstArrayView<FProvenanceCrumb> Crumbs = NavigationViewModel->GetCrumbs();
	const FText Title = Crumbs.IsValidIndex(InCrumbIndex) ? Crumbs[InCrumbIndex].Title : FText::GetEmpty();

	return SNew(SBox)
		.MaxDesiredWidth(FProvenanceStyle::Get().GetFloat("ProvenanceLineage.Navigation.CrumbMaxWidth"))
		[
			SNew(STextBlock)
			.TextStyle(InTextStyle)
			.Text(SProvenanceNavigationBarDetail::MakeSingleLine(Title))
			.ToolTipText(NavigationViewModel->GetCrumbTooltip(InCrumbIndex))
			.OverflowPolicy(ETextOverflowPolicy::MiddleEllipsis)
		];
}

void SProvenanceNavigationBar::OnCrumbClicked(const int32& InCrumbIndex)
{
	NavigationViewModel->NavigateToCrumb(InCrumbIndex);
}

FReply SProvenanceNavigationBar::OnBackClicked()
{
	NavigationViewModel->GoBack();
	return FReply::Handled();
}

FReply SProvenanceNavigationBar::OnForwardClicked()
{
	NavigationViewModel->GoForward();
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE
