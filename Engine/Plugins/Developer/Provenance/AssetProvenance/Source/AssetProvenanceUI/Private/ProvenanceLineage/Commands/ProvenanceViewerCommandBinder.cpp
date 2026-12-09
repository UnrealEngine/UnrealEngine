// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
