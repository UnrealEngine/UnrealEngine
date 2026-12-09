// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "StructUtils/StructView.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"

// SlateCore
#include "Types/SlateEnums.h"

// Slate
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class FDeferredCleanupSlateBrush;
class UCharacterLightingEnvironmentTool;
class ITableRow;
class STableViewBase;
class SWidget;
class SColorBlock;
class UCharacterLightingEnvironmentConfig;
class UWorld;
struct FSlateBrush;
template <typename ItemType> class STileView;
template <typename OptionType> class SComboBox;
template <typename NumericType> class SNumericEntryBox;

/** One selectable lighting environment shown as a tile, built from the tool's environment set scenarios. */
struct FCharacterLightingEnvironmentEntry
{
	/** Scenario Name key (what the tool's SetActiveScenario / GetActiveScenario use). */
	FName Id;

	/** Display name used for the tile tooltip. */
	FText DisplayName;

	/** Tile image. Owned by the widget's thumbnail-brush pool for its lifetime. */
	const FSlateBrush* Thumbnail = nullptr;
};

/**
 * Viewport "Environment" submenu content, driven entirely by a UCharacterLightingEnvironmentTool: it
 * presents the environment tiles, custom presets, background colour and light-rig rotation, and writes
 * the user's edits straight back to the tool.
 */
class CHARACTEREDITTOOLSEDITOR_API SCharacterLightingEnvironmentToolWidget : public SCompoundWidget
{
public:
	SCharacterLightingEnvironmentToolWidget();
	virtual ~SCharacterLightingEnvironmentToolWidget() override;

	/** Returns the default package name (path + asset name) seeding the create-preset Save dialog; empty to abort. */
	DECLARE_DELEGATE_RetVal_OneParam(FString, FOnCreateCustomPreset, const FSoftObjectPath& /*SourceLevel*/);

	SLATE_BEGIN_ARGS(SCharacterLightingEnvironmentToolWidget) {}

		/** The lighting-environment tool this widget drives (shared with the host). Required. */
		SLATE_ARGUMENT(UCharacterLightingEnvironmentTool*, LightingEnvironmentTool)

		/** Host policy: returns the default package name seeding the create-preset Save dialog. */
		SLATE_EVENT(FOnCreateCustomPreset, OnCreateCustomPreset)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/**
	 * Builds tile entries from the tool's environment set scenarios (Id = scenario Name). Creates the
	 * thumbnail brushes into OwnedThumbnailBrushes. Returns empty if no tool / set is available.
	 */
	TArray<FCharacterLightingEnvironmentEntry> MakeEntriesFromScenarios();
	/** Rebuilds the custom-preset combo options from the tool's custom lighting environments. */
	void RebuildCustomPresetOptions();

	/** The environment Id to highlight from the tool (cleared while a custom environment is active). */
	FName GetSelectedEnvironmentId() const;
	/** Selects the tile matching GetSelectedEnvironmentId(), clearing the selection when none matches. */
	void SyncTileSelectionToSelectedId();

	TSharedRef<SWidget> BuildEnvironmentGrid();
	TSharedRef<SWidget> BuildCustomPresetCombo();
	TSharedRef<SWidget> BuildCreatePresetButton();
	TSharedRef<SWidget> BuildBackgroundColorRow();
	TSharedRef<SWidget> BuildLightRotationRow();

	TSharedRef<ITableRow> OnGenerateEnvironmentTile(TSharedPtr<FCharacterLightingEnvironmentEntry> InItem, const TSharedRef<STableViewBase>& InOwnerTable);
	void OnEnvironmentTileSelectionChanged(TSharedPtr<FCharacterLightingEnvironmentEntry> InItem, ESelectInfo::Type InSelectInfo);

	void HandleEnvironmentSelected(FName InId);
	void HandleCustomPresetSelected(const FString& InName);
	void HandleCreateCustomPreset();
	void HandleBackgroundColorChanged(FLinearColor InColor);
	void HandleResetBackgroundColor();
	/** Live slider-drag feedback: previews the rotation on the actors without writing State or committing. */
	void HandlePreviewLightRotation(float InRotation);
	void HandleLightRotationChanged(float InRotation);
	void HandleResetLightRotation();

	/** Re-syncs the widget's controls (tile selection + repaint) from the tool's current state; bound to UCharacterLightingEnvironmentTool::OnChanged. */
	void RefreshFromTool(FConstStructView Payload);

	/** Current background colour from the tool. */
	FLinearColor GetBackgroundColor() const;
	/** Current light-rig rotation from the tool. */
	float GetLightRotation() const;
	bool GetHasBackground() const;
	bool GetHasLightRig() const;

	/** Mechanism target (shared with the host). */
	TWeakObjectPtr<UCharacterLightingEnvironmentTool> LightingEnvironment;

	/** Host policy hook for the create-preset default save path. */
	FOnCreateCustomPreset OnCreateCustomPresetDelegate;

	/** Rotation being previewed during a live slider drag (State isn't written until commit, so the slider polls this); reset on commit. */
	TOptional<float> PreviewLightRotation;

	//~ Tile-grid state
	TArray<TSharedPtr<FCharacterLightingEnvironmentEntry>> EnvironmentItems;
	TSharedPtr<STileView<TSharedPtr<FCharacterLightingEnvironmentEntry>>> EnvironmentTileView;

	//~ Custom-preset combo state
	TArray<TSharedPtr<FString>> CustomPresetOptions;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> CustomPresetComboBox;

	/** The rotation entry box + colour swatch. Their values are cached slate attributes, so RefreshFromTool invalidates them directly to re-pull the tool's values after a programmatic change (e.g. undo/redo). */
	TSharedPtr<SNumericEntryBox<float>> LightRotationEntryBox;
	TSharedPtr<SColorBlock> BackgroundColorBlock;

	/** Owns thumbnail brushes created from EnvironmentSet scenarios for this widget's lifetime. */
	TArray<TSharedPtr<FDeferredCleanupSlateBrush>> OwnedThumbnailBrushes;
};
