// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraGaussianSplatToolkit.h"
#include "GaussianSplat.h"

#include "ViewModels/NiagaraGaussianSplatViewModel.h"
#include "Widgets/SNiagaraGaussianSplatViewport.h"
#include "Widgets/SNiagaraGaussianSplatDetails.h"

#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "NiagaraGaussianSplatToolkit"

namespace NiagaraGaussianSplatToolkitPrivate
{
	const FName NiagaraGaussianSplatEditorAppName = FName("NiagaraGaussianSplatEditorApp");
	const FName ViewportTabId = FName("NiagaraGaussianSplatEditor_Viewport");
	const FName DetailsTabId = FName("NiagaraGaussianSplatEditor_Details");
}

FNiagaraGaussianSplatToolkit::FNiagaraGaussianSplatToolkit()
{
		
}

FNiagaraGaussianSplatToolkit::~FNiagaraGaussianSplatToolkit()
{

}

void FNiagaraGaussianSplatToolkit::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	using namespace NiagaraGaussianSplatToolkitPrivate;

	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_NiagaraSimCacheEditor", "Niagara"));
	
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(ViewportTabId, FOnSpawnTab::CreateSP(this, &FNiagaraGaussianSplatToolkit::SpawnTab_Viewport))
		.SetDisplayName(LOCTEXT("ViewportTab", "Viewport"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &FNiagaraGaussianSplatToolkit::SpawnTab_Details))
		.SetDisplayName(LOCTEXT("DetailsTab", "Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FNiagaraGaussianSplatToolkit::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	using namespace NiagaraGaussianSplatToolkitPrivate;

	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(ViewportTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
}

void FNiagaraGaussianSplatToolkit::Initialize(const EToolkitMode::Type Mode, const TSharedPtr< class IToolkitHost >& InitToolkitHost, UGaussianSplat* Asset)
{
	using namespace NiagaraGaussianSplatToolkitPrivate;

	WeakAsset = Asset;
	if (!::IsValid(Asset))
	{
		return;
	}

	ViewModel = MakeShared<FNiagaraGaussianSplatViewModel>();
	ViewModel->Initialize(this, Asset);

	const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_Niagara_GaussianSplat_Layout_V1")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.8f)
				->AddTab(ViewportTabId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.2f)
				->AddTab(DetailsTabId, ETabState::OpenedTab)
			)
		);

	constexpr bool bCreateDefaultStandaloneMenu = true;
	constexpr bool bCreateDefaultToolbar = true;
	InitAssetEditor(Mode, InitToolkitHost, NiagaraGaussianSplatEditorAppName, StandaloneDefaultLayout, bCreateDefaultStandaloneMenu, bCreateDefaultToolbar, WeakAsset.Get());
	ExtendToolbar();
	RegenerateMenusAndToolbars();
}

FName FNiagaraGaussianSplatToolkit::GetToolkitFName() const
{
	return FName("NiagaraGaussianSplatEditor");
}

FText FNiagaraGaussianSplatToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("AppLabel", "NiagaraGaussianSplatEditor");
}

FString FNiagaraGaussianSplatToolkit::GetWorldCentricTabPrefix() const
{
	return LOCTEXT("WorldCentricTabPrefix", "NiagaraGaussianSplatEditor ").ToString();
}

FLinearColor FNiagaraGaussianSplatToolkit::GetWorldCentricTabColorScale() const
{
	return FLinearColor::White;
}

TSharedRef<SDockTab> FNiagaraGaussianSplatToolkit::SpawnTab_Viewport(const FSpawnTabArgs& Args)
{
	using namespace NiagaraGaussianSplatToolkitPrivate;

	check(Args.GetTabId().TabType == ViewportTabId);

	return
		SNew(SDockTab)
		[
			SNew(SNiagaraGaussianSplatViewport, ViewModel)
		];
}

TSharedRef<SDockTab> FNiagaraGaussianSplatToolkit::SpawnTab_Details(const FSpawnTabArgs& Args)
{
	using namespace NiagaraGaussianSplatToolkitPrivate;

	check(Args.GetTabId().TabType == DetailsTabId);

	return
		SNew(SDockTab)
		[
			SNew(SNiagaraGaussianSplatDetails, ViewModel)
		];
}

void FNiagaraGaussianSplatToolkit::ExtendToolbar()
{
}

#undef LOCTEXT_NAMESPACE
