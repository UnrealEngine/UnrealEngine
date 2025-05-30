// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SClothEditorViewportToolBarBase.h"

#define UE_API CHAOSCLOTHASSETEDITOR_API

class FExtender;
class FUICommandList;
class SChaosClothAssetEditorRestSpaceViewport;
namespace UE::Chaos::ClothAsset { class FChaosClothEditorRestSpaceViewportClient; }

/**
 * Toolbar that shows up at the top of the rest space viewport
 */
class SChaosClothAssetEditorRestSpaceViewportToolBar : public SChaosClothAssetEditorViewportToolBarBase
{
public:
	SLATE_BEGIN_ARGS(SChaosClothAssetEditorRestSpaceViewportToolBar) {}
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
		SLATE_ARGUMENT(TSharedPtr<FExtender>, Extenders)
		SLATE_ARGUMENT(TSharedPtr<UE::Chaos::ClothAsset::FChaosClothEditorRestSpaceViewportClient>, RestSpaceViewportClient)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, TSharedPtr<class SChaosClothAssetEditorRestSpaceViewport> InChaosClothAssetEditorViewport);

private:

	UE_API float GetCameraPointLightIntensity() const;
	UE_API void CameraPointLightIntensityChanged(float NewValue);
	UE_API bool IsRenderModeEnabled() const;

	UE_API TSharedRef<SWidget> GenerateLightMenu();
	UE_API TSharedRef<SWidget> GenerateClothRestSpaceViewportOptionsMenu();

	UE_API TSharedRef<SWidget> MakeOptionsMenu();
	UE_API TSharedRef<SWidget> MakeDisplayToolBar(const TSharedPtr<FExtender> InExtenders);
	UE_API TSharedRef<SWidget> MakeToolBar(const TSharedPtr<FExtender> InExtenders);

	UE_API FText GetViewModeMenuLabel() const;
	UE_API const FSlateBrush* GetViewModeMenuLabelIcon() const;
	UE_API TSharedRef<SWidget> GenerateViewModeMenuContent() const;

	UE_API void RegisterViewModeMenuContent();

	/** The viewport that we are in */
	TWeakPtr<class SChaosClothAssetEditorRestSpaceViewport> ChaosClothAssetEditorRestSpaceViewportPtr;

	/** Client associated with the viewport we are in */
	TSharedPtr<UE::Chaos::ClothAsset::FChaosClothEditorRestSpaceViewportClient> RestSpaceViewportClient;

	TSharedPtr<FUICommandList> CommandList;
};

#undef UE_API
