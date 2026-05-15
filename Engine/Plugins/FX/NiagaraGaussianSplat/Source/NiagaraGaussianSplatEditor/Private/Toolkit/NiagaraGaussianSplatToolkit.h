// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Toolkits/IToolkitHost.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "UObject/WeakObjectPtr.h"

class UGaussianSplat;
class FNiagaraGaussianSplatViewModel;

// Editor for Niagara Gaussian Splats
class FNiagaraGaussianSplatToolkit : public FAssetEditorToolkit
{
public:
	FNiagaraGaussianSplatToolkit();
	~FNiagaraGaussianSplatToolkit();
	
	virtual void RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager) override;

	void Initialize(const EToolkitMode::Type Mode, const TSharedPtr<class IToolkitHost>& InitToolkitHost, UGaussianSplat* Asset);

	// BEGIN: IToolkit Interface
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	// END: IToolkit Interface

protected:
	/** The workspace menu category of this toolkit */
	TSharedPtr<FWorkspaceItem> WorkspaceMenuCategory;	

private:
	TSharedRef<SDockTab> SpawnTab_Viewport(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& Args);

	void ExtendToolbar();

private:
	TWeakObjectPtr<UGaussianSplat>		WeakAsset;
	TSharedPtr<FNiagaraGaussianSplatViewModel>	ViewModel;
};
