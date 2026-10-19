// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Diff/NiagaraDiffStackFocus.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

class FActiveTimerHandle;
class FNiagaraSystemViewModel;
class IDetailCustomization;
class SWidgetSwitcher;
class UNiagaraStackEntry;
class UNiagaraSystem;

/** One side of a system diff: the system's stack, read only and isolated from the asset it was built from. */
class SNiagaraSystemDiffStackPane : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSystemDiffStackPane) {}
		SLATE_ARGUMENT(UNiagaraSystem*, System)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, TitleToolTip)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraSystemDiffStackPane() override;

	/** Shows the emitter or system the focus belongs to and scrolls to the closest matching row; an empty focus shows everything, and a focus on an emitter this side doesn't have shows nothing. */
	void Focus(const FNiagaraDiffStackFocus& InFocus);

private:
	/** The stack widget only rebuilds its tree on tick, so a row in a newly selected emitter can't be scrolled to until then. */
	EActiveTimerReturnType SelectPendingRow(double InCurrentTime, float InDeltaTime);

	/** Advanced rows are filtered out until their item shows advanced; returns true if any item had to be switched. */
	bool RevealAdvancedAncestors(UNiagaraStackEntry& Row);
	void SelectAll();

	TSharedRef<SWidget> MakeUserParametersView(UNiagaraSystem& System);
	TSharedRef<IDetailCustomization> MakeUserParameterDetails();
	FName GetHighlightedUserParameter() const;

	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;
	TSharedPtr<SWidgetSwitcher> ContentSwitcher;
	FName HighlightedUserParameter;
	TWeakObjectPtr<UNiagaraStackEntry> CurrentOwnerRoot;
	TWeakObjectPtr<UNiagaraStackEntry> PendingRow;
	int32 PendingRowFrameDelay = 0;
	TSharedPtr<FActiveTimerHandle> PendingRowTimer;
};
