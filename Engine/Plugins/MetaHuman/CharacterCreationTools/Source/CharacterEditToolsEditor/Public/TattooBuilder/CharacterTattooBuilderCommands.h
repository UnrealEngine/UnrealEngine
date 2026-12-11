// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Templates/SharedPointer.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

/**
 * Discrete actions of the Tattoo Builder UI (UV canvas, layer stack, panel, viewport). Registered by the CharacterEditToolsEditor
 * module, so users remap them in Editor Preferences > Keyboard Shortcuts under "Tattoo Builder". The default chords are
 * the default chords. Widgets bind them through an FUICommandList (FCharacterTattooBuilderViewModel::MapLayerCommands
 * for the layer actions) and never test keys themselves.
 *
 * Continuous gestures (pan button, pan hold key, snap / aspect-lock modifiers, zoom step) are not commands: they live in
 * UCharacterTattooBuilderConfig::Input (FCharacterTattooBuilderInputSettings).
 */
class FCharacterTattooBuilderCommands : public TCommands<FCharacterTattooBuilderCommands>
{
public:
	/** Binding context name (Keyboard Shortcuts section "Tattoo Builder"). */
	static UE_API const FName ContextName;

	UE_API FCharacterTattooBuilderCommands();

	//~Begin TCommands interface
	UE_API virtual void RegisterCommands() override;
	//~End TCommands interface

	/** Removes the selected layer (Delete, alternate Backspace). */
	TSharedPtr<FUICommandInfo> DeleteLayer;
	/** Duplicates the selected layer and selects the copy (Ctrl+D). */
	TSharedPtr<FUICommandInfo> DuplicateLayer;
	/** Resets the canvas zoom and pan of the active surface (F). */
	TSharedPtr<FUICommandInfo> FitView;
	/**
	 * Cancels the live canvas drag, pan or opacity-slider drag; the edit is dropped and a pan returns to its start (Escape). In the
	 * viewport: cancels a live gesture, else disarms the armed artwork, else clears the selection.
	 */
	TSharedPtr<FUICommandInfo> CancelGesture;
	/** Scales the selected layer up by Viewport.KeyboardResizeFactor (W). Canvas and viewport. */
	TSharedPtr<FUICommandInfo> GrowLayer;
	/** Scales the selected layer down (S). */
	TSharedPtr<FUICommandInfo> ShrinkLayer;
	/** Rotates the selected layer by +Viewport.KeyboardRotateDegrees (A). */
	TSharedPtr<FUICommandInfo> RotateLayerLeft;
	/** Rotates by −Viewport.KeyboardRotateDegrees (D). */
	TSharedPtr<FUICommandInfo> RotateLayerRight;
	/** Move the selected layer by Viewport.KeyboardMoveUVStep / KeyboardMoveStampCm as seen (Up/Down/Left/Right arrows). Canvas and viewport. */
	TSharedPtr<FUICommandInfo> MoveLayerUp;
	TSharedPtr<FUICommandInfo> MoveLayerDown;
	TSharedPtr<FUICommandInfo> MoveLayerLeft;
	TSharedPtr<FUICommandInfo> MoveLayerRight;
	/** Hide/show the outfit (no default chord). */
	TSharedPtr<FUICommandInfo> ToggleHideOutfit;
	/** Stamp footprints on the canvas on/off (no default chord). */
	TSharedPtr<FUICommandInfo> ToggleFootprints;

	/**
	 * All commands with an active chord the viewport tool listens to (built from the commands, never from EKeys): GrowLayer,
	 * ShrinkLayer, RotateLayerLeft, RotateLayerRight, MoveLayerUp/Down/Left/Right, CancelGesture, ToggleHideOutfit, DeleteLayer,
	 * DuplicateLayer.
	 */
	UE_API TArray<TSharedPtr<FUICommandInfo>> GetViewportCommands() const;
};

#undef UE_API
