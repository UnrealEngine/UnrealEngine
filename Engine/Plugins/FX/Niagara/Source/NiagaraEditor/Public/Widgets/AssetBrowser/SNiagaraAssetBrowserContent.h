// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "FrontendFilterBase.h"
#include "NiagaraAssetTagDefinitions.h"
#include "Filters/GenericFilter.h"
#include "Filters/SAssetFilterBar.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API NIAGARAEDITOR_API

class SNiagaraAssetBrowserContent : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnShouldFilterAsset, const FAssetData&)
	DECLARE_DELEGATE_RetVal(TArray<TSharedRef<FFrontendFilter>>, FOnGetExtraFrontendFilters)
	
	SLATE_BEGIN_ARGS(SNiagaraAssetBrowserContent)
		{
		}
		SLATE_ARGUMENT(FAssetPickerConfig, InitialConfig)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	UE_API void Construct(const FArguments& InArgs);

	UE_API void SetARFilter(FARFilter InFilter);

	UE_API TArray<FAssetData> GetCurrentSelection() const;
private:	
	FRefreshAssetViewDelegate RefreshAssetViewDelegate;
	FSyncToAssetsDelegate SyncToAssetsDelegate;
	FSetARFilterDelegate SetNewFilterDelegate;
	FGetCurrentSelectionDelegate GetCurrentSelectionDelegate;

	FAssetPickerConfig InitialAssetPickerConfig;
};

#undef UE_API
