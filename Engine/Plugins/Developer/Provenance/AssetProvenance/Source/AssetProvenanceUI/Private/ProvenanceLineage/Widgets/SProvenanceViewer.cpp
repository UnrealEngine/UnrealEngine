// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/SProvenanceViewer.h"

#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "ProvenanceLineage/ProvenanceViewerApp.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceLineage/Widgets/Navigation/SProvenanceNavigationBar.h"
#include "ProvenanceLineage/Widgets/SProvenanceLineage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

namespace UE::AssetProvenanceUI
{
void SProvenanceViewer::Construct(const FArguments& InArgs, const TSharedRef<FProvenanceViewerApp>& InApp)
{
	App = InApp;

	const FProvenanceViewerViewModels& ViewModels = App->GetViewModels();

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SProvenanceNavigationBar, ViewModels.NavigationViewModel)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(LineageSlot, SBox)
		]
	];

	ShowCurrentLineage();
	ViewModels.NavigationViewModel->OnLocationChanged().AddSP(this, &SProvenanceViewer::OnLocationChanged);
}

FReply SProvenanceViewer::OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	return App->GetCommandBinder().GetCommandList()->ProcessCommandBindings(InKeyEvent) ? FReply::Handled() : FReply::Unhandled();
}

FReply SProvenanceViewer::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return App->GetCommandBinder().GetCommandList()->ProcessCommandBindings(InMouseEvent) ? FReply::Handled() : FReply::Unhandled();
}

FReply SProvenanceViewer::OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Pressing the back button twice quickly arrives as a double click.
	return App->GetCommandBinder().GetCommandList()->ProcessCommandBindings(InMouseEvent) ? FReply::Handled() : FReply::Unhandled();
}

void SProvenanceViewer::ShowCurrentLineage()
{
	const FProvenanceViewerViewModels& ViewModels = App->GetViewModels();
	const FProvenanceNavigationViewModel& Navigation = *ViewModels.NavigationViewModel;

	for (auto It = LineagesByLocation.CreateIterator(); It; ++It)
	{
		if (!Navigation.IsLocationInHistory(It.Key()))
		{
			It.RemoveCurrent();
		}
	}

	const int32 LocationId = Navigation.GetCurrentLocationId();
	if (const TSharedRef<SWidget>* const Existing = LineagesByLocation.Find(LocationId))
	{
		LineageSlot->SetContent(*Existing);
		return;
	}

	const TSharedRef<SWidget> Lineage = SNew(SProvenanceLineage, ViewModels.LineageViewModel, ViewModels.NavigationViewModel, Navigation.GetCurrentManifestIndex())
		.IsIngredient(Navigation.GetCrumbs().Num() > 1);
	LineagesByLocation.Add(LocationId, Lineage);
	LineageSlot->SetContent(Lineage);
}

void SProvenanceViewer::OnLocationChanged()
{
	ShowCurrentLineage();
}
}
