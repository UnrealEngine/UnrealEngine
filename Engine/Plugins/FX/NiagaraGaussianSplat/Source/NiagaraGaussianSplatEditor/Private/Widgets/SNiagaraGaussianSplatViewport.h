// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "AdvancedPreviewScene.h"
#include "SCommonEditorViewportToolbarBase.h"
#include "SEditorViewport.h"

class UNiagaraComponent;

class FNiagaraGaussianSplatViewModel;

class SNiagaraGaussianSplatViewport : public SEditorViewport, public ICommonEditorViewportToolbarInfoProvider
{
	SLATE_BEGIN_ARGS(SNiagaraGaussianSplatViewport) {}
	SLATE_END_ARGS()
	
public:
	void Construct(FArguments InArgs, TSharedPtr<FNiagaraGaussianSplatViewModel> ViewModel);
	virtual ~SNiagaraGaussianSplatViewport() override;

	// BEGIN: ICommonEditorViewportToolbarInfoProvider interface
	virtual TSharedRef<class SEditorViewport> GetViewportWidget() override;
	virtual TSharedPtr<FExtender> GetExtenders() const override;
	virtual void OnFloatingButtonClicked() override;
	// END: ICommonEditorViewportToolbarInfoProvider interface

	// BEGIN: SEditorViewport interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual TSharedPtr<SWidget> BuildViewportToolbar() override;
	virtual EVisibility OnGetViewportContentVisibility() const override;
	virtual void BindCommands() override;
	virtual void OnFocusViewportToSelection() override;
	virtual bool IsVisible() const override;
public:
	// END: SEditorViewport interface

	void ToggleOrbit();
	bool IsToggleOrbitChecked() const;

private:
	TSharedPtr<FAdvancedPreviewScene>						AdvancedPreviewScene;
	TSharedPtr<class FNiagaraGaussianSplatViewportClient>	ViewportClient;
	TSharedPtr<FNiagaraGaussianSplatViewModel>				ViewModel;
};
