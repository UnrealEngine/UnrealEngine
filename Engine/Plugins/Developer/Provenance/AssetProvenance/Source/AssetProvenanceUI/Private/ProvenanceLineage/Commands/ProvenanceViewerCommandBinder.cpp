// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/Commands/ProvenanceViewerCommandBinder.h"

#include "Framework/Commands/UICommandList.h"
#include "ProvenanceLineage/Commands/ProvenanceViewerCommands.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"
#include "ProvenanceLineage/ViewModels/ProvenanceViewerViewModels.h"

namespace UE::AssetProvenanceUI
{
FProvenanceViewerCommandBinder::FProvenanceViewerCommandBinder(const FProvenanceViewerViewModels& InViewModels)
	: NavigationViewModel(InViewModels.NavigationViewModel)
	, CommandList(MakeShared<FUICommandList>())
{
	const FProvenanceViewerCommands& Commands = FProvenanceViewerCommands::Get();
	CommandList->MapAction(Commands.GoBack,
		FExecuteAction::CreateSP(NavigationViewModel, &FProvenanceNavigationViewModel::GoBack),
		FCanExecuteAction::CreateSP(NavigationViewModel, &FProvenanceNavigationViewModel::CanGoBack)
		);
	CommandList->MapAction(Commands.GoForward,
		FExecuteAction::CreateSP(NavigationViewModel, &FProvenanceNavigationViewModel::GoForward),
		FCanExecuteAction::CreateSP(NavigationViewModel, &FProvenanceNavigationViewModel::CanGoForward)
		);
}
}
