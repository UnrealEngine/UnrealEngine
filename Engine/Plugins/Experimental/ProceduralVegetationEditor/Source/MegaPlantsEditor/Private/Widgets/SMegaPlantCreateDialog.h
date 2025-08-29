// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"

class UMegaPlant;

class SMegaPlantCreateDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMegaPlantCreateDialog)
		{}
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	SLATE_END_ARGS()

private:
	bool GetCreateButtonEnabled() const;

	FReply OnMegaPlantCreate();
	FReply OnMegaPlantCreateNew();
	FReply OnMegaPlantCancelled();

public:
	void Construct(const FArguments& InArgs);

	static bool OpenCreateModal(const FText& TitleText, TObjectPtr<UMegaPlant>& SampleMegaPlant);
private:
	TWeakPtr<SWindow> WeakParentWindow;

	bool bPressedOk = false; 
	bool bCreateNew = false;

	FAssetData SelectedMegaPlant;
};
