// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SClothEditorViewportToolBarBase.h"

#define UE_API CHAOSCLOTHASSETEDITOR_API

class FExtender;
class FUICommandList;
class SChaosClothAssetEditor3DViewport;

/**
 * Toolbar that shows up at the top of the 3d viewport
 */
class SChaosClothAssetEditor3DViewportToolBar : public SChaosClothAssetEditorViewportToolBarBase
{
public:
	SLATE_BEGIN_ARGS(SChaosClothAssetEditor3DViewportToolBar) {}
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
		SLATE_ARGUMENT(TSharedPtr<FExtender>, Extenders)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, TSharedPtr<class SChaosClothAssetEditor3DViewport> InChaosClothAssetEditor3DViewport);

private:
	UE_API TSharedRef<SWidget> MakeOptionsMenu();
	UE_API TSharedRef<SWidget> MakeDisplayToolBar(const TSharedPtr<FExtender> InExtenders);
	UE_API TSharedRef<SWidget> MakeToolBar(const TSharedPtr<FExtender> InExtenders);
	UE_API FText GetDisplayString() const;
	UE_API FText GetLODMenuLabel() const;
	UE_API TSharedRef<SWidget> MakeLODMenu() const;

	/** The viewport that we are in */
	TWeakPtr<class SChaosClothAssetEditor3DViewport> ChaosClothAssetEditor3DViewportPtr;

	TSharedPtr<FUICommandList> CommandList;
};

#undef UE_API
