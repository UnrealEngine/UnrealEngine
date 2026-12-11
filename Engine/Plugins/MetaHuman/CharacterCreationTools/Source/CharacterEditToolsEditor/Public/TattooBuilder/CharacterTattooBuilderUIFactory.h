// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FCharacterTattooBuilderViewModel;
class SWidget;
class UCharacterEditTattooBuilderTool;

/** Where the host puts the tattoo UI. Chosen by the interactive tool; only LeftPanel is built in v1. */
enum class ECharacterTattooBuilderCanvasPlacement : uint8
{
	LeftPanel,
	Tab,
};

/**
 * The single factory every host uses (left panel today, tab/window later). Widgets only talk to the model
 * (UCharacterEditTattooBuilderTool) and the view-model. When the context has no view-model, one is made from the model.
 */
namespace UE::CharacterEditToolsEditor::Tattoo::UIFactory
{
	/** What every tattoo widget is built from: the model, the shared view-model and (optionally) the selected-layer details. */
	struct FUIContext
	{
		TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
		TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
		/** Details view of the selected-layer property set, made by the ITF tool (null in standalone hosts/tests). */
		TSharedPtr<SWidget> LayerDetails;
		/** Where the host shows the UI (the panel's minimum width only applies to the left panel). */
		ECharacterTattooBuilderCanvasPlacement CanvasPlacement = ECharacterTattooBuilderCanvasPlacement::LeftPanel;
	};

	/** The whole tool panel: status, UV canvas (MakeUVCanvas), layer stack, details, presets. */
	UE_API TSharedRef<SWidget> MakePanel(const FUIContext& InContext);
	/** The UV canvas view of the model's active surface: view toolbar (surface tabs, guides, zoom), canvas, lock ratio + hint. */
	UE_API TSharedRef<SWidget> MakeUVCanvas(const FUIContext& InContext);
	UE_API TSharedRef<SWidget> MakeLayerStack(const FUIContext& InContext);
	/**
	 * The tattoo library (SCharacterTattooBuilderGallery): "Tattoo Library" header with the UV (2D) /
	 * Viewport (3D) placement cards, search, one folder per config tag, thumbnail tiles (click / Enter / Space, drag to the canvas
	 * or the body) and "Use project texture…". Built only from the model and the view-model.
	 */
	UE_API TSharedRef<SWidget> MakeGallery(const FUIContext& InContext);
	/** The context with a view-model (made from the model when missing). */
	UE_API FUIContext Complete(const FUIContext& InContext);
}

#undef UE_API
