// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/ProvenanceViewerWidgetUtils.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"
#include "ProvenanceLineage/Widgets/SProvenanceLineage.h"
#include "ProvenanceStyle.h"
#include "Widgets/SWindow.h"

namespace UE::AssetProvenanceUI::ProvenanceViewerWidgetUtilsDetail
{
/** Parents the window to the editor's root window, so it stays above the editor. */
static void ShowWindow(const TSharedRef<SWindow>& InWindow)
{
	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow)
	{
		FSlateApplication::Get().AddWindowAsNativeChild(InWindow, RootWindow.ToSharedRef());
		return;
	}

	FSlateApplication::Get().AddWindow(InWindow);
}
}

namespace UE::AssetProvenanceUI
{
void OpenProvenanceLineageWindow(TAttribute<const AssetProvenance::IProvenanceReader*> InReader, const FText& InTitle)
{
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(InTitle)
		.ClientSize(FProvenanceStyle::Get().GetVector("ProvenanceLineage.WindowSize"))
		[
			MakeProvenanceLineageWidget(MoveTemp(InReader))
		];
	ProvenanceViewerWidgetUtilsDetail::ShowWindow(Window);
}

TSharedRef<SWidget> MakeProvenanceLineageWidget(TAttribute<const AssetProvenance::IProvenanceReader*> InReader)
{
	const TSharedRef<FProvenanceLineageViewModel> ViewModel = MakeShared<FProvenanceLineageViewModel>(MoveTemp(InReader));
	return SNew(SProvenanceLineage, ViewModel);
}
}
