// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "StylizedTextureSynthesisTypes.h"
#include "Styling/SlateBrush.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "TextureSynthesisTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FCharacterTextureSynthesisInputsContext;
class FScopedTransaction;
class IPropertyHandle;
class SCharacterTextureSynthesisTintSlider;
class SCharacterUVColorPicker;
class UTexture2D;
enum class ECharacterUVColorPickerDisplay : uint8;
struct FCharacterTextureSynthesisInputsRowArgs;

namespace UE::TextureSynthesis
{
	class ITextureSynthesisModel;
	class IStylizedTextureSynthesisModel;
}

/** The rows the material edit panel draws for the stylized model's inputs, one SCharacterTextureSynthesisInputs each, in this order. */
enum class ECharacterTextureSynthesisInputsRow : uint8
{
	/**
	 * The skin tone picker (SCharacterUVColorPicker): a color block that opens the picker window, or the swatch in place
	 * (the swatch of the current tint, U and V), as the panel's view options choose.
	 */
	SkinTone,
	/**
	 * The skin tint: a bar of the model's skin slices in their colors at the current skin position, with a handle on the
	 * current slice, and a numeric entry of the slice's tint value.
	 */
	SkinTint,
	/** The lip color picker, as the skin tone one. */
	LipColor,
	/** The lip tint, as the skin tint. */
	LipTint,
	/** The face texture index: an integer entry from 0 to the model's face texture count - 1. */
	FaceTextureIndex,
};

/**
 * Where the pickers of one inputs property show their stored colors, shared by its rows: a picker row and its tint row
 * show the same position. A color resolves to the position IStylizedTextureSynthesisModel::GetPickerPosition finds, once
 * per color. A row that writes a color it picked remembers the position it picked it at, so the marker stays where the
 * user put it (GetPickerPosition returns a pixel center, and a color can occur at more than one position of a slice).
 */
class FCharacterTextureSynthesisPickerPositions
{
public:
	using EColorPicker = UE::TextureSynthesis::EColorPicker;

	/** A slice and a position in it, V upward. */
	struct FPosition
	{
		int32 Slice = 0;
		FVector2f UV = FVector2f(0.5f);
	};

	/**
	 * The position InModel's InPicker shows InColor at. A color the picker does not contain shows at the nearest one; when
	 * the model finds none, at the middle of the middle slice.
	 */
	FPosition Resolve(const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel, EColorPicker InPicker, const FColor& InColor);

	/** Records that InColor was picked at InPosition of InPicker, so that Resolve returns InPosition for it. */
	void Remember(const UE::TextureSynthesis::IStylizedTextureSynthesisModel& InModel, EColorPicker InPicker, const FColor& InColor, const FPosition& InPosition);

private:
	struct FEntry
	{
		const UE::TextureSynthesis::IStylizedTextureSynthesisModel* Model = nullptr;
		FColor Color;
		FPosition Position;
	};
	TOptional<FEntry> Entries[2];
};

/**
 * One row of a stylized texture synthesis inputs property (FStylizedTextureSynthesisInputs) in the material edit panel
 * (see ECharacterTextureSynthesisInputsRow). The pickers use SCharacterUVColorPicker as the panel's UV color rows do: the
 * row shows the current color, and a click opens the same picker window (swatch, U and V), showing the model's image of
 * the slice the tint row selects. Everything a row shows comes from the stylized UI extension
 * (IStylizedTextureSynthesisModel) of the model that the inputs context's texture synthesis tool loaded; the rows are
 * disabled until it is there. The inputs store colors; the rows show them at their picker positions
 * (FCharacterTextureSynthesisPickerPositions) and write the color of the position picked. Edits go through the property handle like the panel's other rows: a drag previews (an
 * interactive change, which the material edit tool previews), the release commits in one transaction.
 */
class SCharacterTextureSynthesisInputs : public SCompoundWidget
{
public:
	using EColorPicker = UE::TextureSynthesis::EColorPicker;

	SLATE_BEGIN_ARGS(SCharacterTextureSynthesisInputs)
		: _Row(ECharacterTextureSynthesisInputsRow::SkinTone)
	{}

		/** The inputs property, of FStylizedTextureSynthesisInputs. */
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, InputsHandle)

		/** The texture synthesis tool, session and model the rows are drawn for. */
		SLATE_ARGUMENT(TSharedPtr<FCharacterTextureSynthesisInputsContext>, Context)

		/** The row this widget draws. */
		SLATE_ARGUMENT(ECharacterTextureSynthesisInputsRow, Row)

		/** The picker positions shared with the property's other rows; the widget makes its own when not set. */
		SLATE_ARGUMENT(TSharedPtr<FCharacterTextureSynthesisPickerPositions>, Positions)

		/** How a picker row shows its picker; unset, collapsed. The panel binds it to its view options. */
		SLATE_ATTRIBUTE(ECharacterUVColorPickerDisplay, PickerDisplay)

		/** Whether a picker row shows its color's value; unset, hidden. The panel binds it to its view options. */
		SLATE_ATTRIBUTE(bool, bShowPickerValue)

		/** Whether a picker row shows its picker's U and V sliders; unset, shown. The panel binds it to its view options. */
		SLATE_ATTRIBUTE(bool, bShowPickerUVSliders)

	SLATE_END_ARGS()

	/** Out of line, as the members include a TUniquePtr of a type declared here only. */
	SCharacterTextureSynthesisInputs();
	virtual ~SCharacterTextureSynthesisInputs() override;

	void Construct(const FArguments& InArgs);

	/**
	 * Adds the stylized rows (Skin Tint, Skin Tone, Lip Tint, Lip Color, Face Texture Index) of one inputs property. Each
	 * tint is above its picker, so that an expanded picker is seen changing with it. The pickers follow the panel's view
	 * options (UCharacterMaterialEditViewSettings), and their rows' context menus copy and paste the color's value.
	 */
	static void AddRows(const FCharacterTextureSynthesisInputsRowArgs& InArgs);

	/** The label of InRow in the panel's name column. */
	static FText GetRowLabel(ECharacterTextureSynthesisInputsRow InRow);

	/** The row this widget draws. */
	ECharacterTextureSynthesisInputsRow GetRow() const
	{
		return Row;
	}

	/** The edited inputs; false when they cannot be read (no or several objects edited). */
	bool GetValues(FStylizedTextureSynthesisInputs& OutValues) const;

	/** Whether the model's stylized UI extension is there; the rows are disabled until it is. */
	bool IsModelReady() const;

	/** Why the rows are disabled; empty while they are enabled. */
	FText GetStatusText() const;

	/** The color InPicker shows: the stored color. */
	FLinearColor GetPickerColor(EColorPicker InPicker) const;

	/** The slice and position InPicker shows the stored color at; unset until the model is ready and the values read. */
	TOptional<FCharacterTextureSynthesisPickerPositions::FPosition> GetPickerPosition(EColorPicker InPicker) const;

	/** The swatch drawn for InPicker: the model's image of the current slice, or a neutral placeholder. */
	const FSlateBrush* GetSwatchBrush(EColorPicker InPicker) const;

	/** The slice images InPicker keeps (FSliceCache), for tests. */
	int32 GetNumCachedSlices(EColorPicker InPicker) const;

	/** The slice images a picker keeps; a slider drag passes through every slice, which would otherwise keep them all. */
	static constexpr int32 MaxCachedSlices = 4;

	/** The number of face textures the index can name: 0 until the model is ready. */
	int32 GetNumFaceTextures() const;

	/** The picker of a SkinTone or LipColor row; null for the other rows. */
	TSharedPtr<SCharacterUVColorPicker> GetColorPicker() const
	{
		return ColorPicker;
	}

	/** The colored tint slider of a SkinTint or LipTint row; null for the other rows. */
	TSharedPtr<SCharacterTextureSynthesisTintSlider> GetTintSlider() const
	{
		return TintSlider;
	}

	/** The numeric entry beside the tint slider (the slice's tint value, typed or spun); null for the other rows. */
	TSharedPtr<SWidget> GetTintEntry() const
	{
		return TintEntry;
	}

	/** The face texture index entry of a FaceTextureIndex row; null for the other rows. */
	TSharedPtr<SWidget> GetFaceTextureIndexEntry() const
	{
		return FaceTextureIndexEntry;
	}

	/** The tooltip of the face texture index entry: the index, the last index and the model's name of the face texture. */
	FText GetFaceTextureIndexToolTip() const;

	/**
	 * The colors the tint slider of InPicker draws, one per slice: the model's picker color of each slice at the current
	 * position, the color a move of the tint to that slice gives. Empty until the model is ready or when the values
	 * cannot be read. Computed again only when the position, the slice count or the model changes.
	 */
	const TArray<FLinearColor>& GetTintColors(EColorPicker InPicker) const;

	/**
	 * Whether this row differs from its default (the row's reset to default): a picker row when the color is not the one
	 * at the middle of its slice, a tint row when the slice is not the middle one, the face texture row when the index is
	 * not the struct's default.
	 */
	bool DiffersFromDefault() const;

	/**
	 * Moves this row to its default in one commit: a picker row to the middle of the current slice, a tint row to the
	 * middle slice at the current position, the face texture row to the struct's default index.
	 */
	void ResetToDefault();

	// The handlers of the child widgets, public so tests drive them as the widgets do. Each writes through the handle,
	// so any row's widget edits every field.

	/** A position picked in InPicker's swatch or typed in its U/V sliders; V upward. */
	void HandleUVChanged(EColorPicker InPicker, const FVector2f& InUV, bool bInIsDragging);

	/** InPicker's tint row slid over the slices (interactive) or was released or typed into. */
	void HandleSliceChanged(EColorPicker InPicker, int32 InSlice, bool bInIsInteractive);

	/** The face texture index spun (interactive) or was released or typed into; clamped to the model's range. */
	void HandleFaceTextureIndexChanged(int32 InFaceTextureIndex, bool bInIsInteractive);

	/**
	 * A color typed or pasted as InPicker's value: moves the picker to the position the model finds for it, its nearest
	 * in-gamut color, and commits that color in one transaction. False while the model is not ready or finds no position.
	 */
	bool HandleColorValueEntered(EColorPicker InPicker, const FColor& InColor);

private:
	/** Edits the inputs through the handle: interactive changes preview, others commit as one transaction. */
	void WriteValues(TFunctionRef<void(FStylizedTextureSynthesisInputs&)> InEdit, bool bInIsInteractive);

	/** Writes the color of InPosition of InPicker and remembers the position for it. */
	void WritePickerPosition(EColorPicker InPicker, const FCharacterTextureSynthesisPickerPositions::FPosition& InPosition, bool bInIsInteractive);

	/** The middle slice of the model's pickers; 0 while the model is not ready. */
	int32 GetMiddleSlice() const;

	/** The loaded model, kept alive by the returned pointer, and its stylized extension (null when it has none). */
	const UE::TextureSynthesis::IStylizedTextureSynthesisModel* GetStylizedModel(TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel>& OutModel) const;

	int32 GetNumPickerSlices() const;

	/** Drops the cached slices when another model, or the same one reloaded, serves the rows. */
	void UpdateSliceCache() const;

	TSharedRef<SWidget> MakePicker(EColorPicker InPicker);

	/** The picker of InRow, or none for the rows without one. */
	static TOptional<EColorPicker> GetRowPicker(ECharacterTextureSynthesisInputsRow InRow);
	TSharedRef<SWidget> MakeTintSlider(EColorPicker InPicker);
	TSharedRef<SWidget> MakeFaceTextureIndexEntry();

	TSharedPtr<IPropertyHandle> InputsHandle;
	TSharedPtr<FCharacterTextureSynthesisInputsContext> Context;
	ECharacterTextureSynthesisInputsRow Row = ECharacterTextureSynthesisInputsRow::SkinTone;
	TSharedPtr<FCharacterTextureSynthesisPickerPositions> Positions;
	TAttribute<ECharacterUVColorPickerDisplay> PickerDisplay;
	TAttribute<bool> bShowPickerValue;
	TAttribute<bool> bShowPickerUVSliders;
	TSharedPtr<SCharacterUVColorPicker> ColorPicker;
	TSharedPtr<SCharacterTextureSynthesisTintSlider> TintSlider;
	TSharedPtr<SWidget> TintEntry;
	TSharedPtr<SWidget> FaceTextureIndexEntry;

	/**
	 * The latest slice images made, per picker and slice (at most MaxCachedSlices; the least recently shown is dropped first,
	 * never the one the brush shows), so that going back to a recent slice renders nothing.
	 */
	struct FSliceCache
	{
		TMap<int32, TStrongObjectPtr<UTexture2D>> Textures;
		/** The cached slices, the most recently shown last. */
		TArray<int32> RecentSlices;
		FSlateBrush Brush;
	};
	mutable FSliceCache SliceCaches[2];

	/** The tint slider's colors per picker, and the position they were computed for. */
	struct FTintColorCache
	{
		TArray<FLinearColor> Colors;
		FVector2f UV = FVector2f(-1.0f);
	};
	mutable FTintColorCache TintColorCaches[2];
	mutable TWeakPtr<const UE::TextureSynthesis::ITextureSynthesisModel> CachedModel;
	mutable FString CachedModelVersion;

	/**
	 * The transaction of a drag, open from its first interactive change to the release, so that it records the inputs as
	 * they were before the drag and the release lands in it (as the property editor's numeric sliders do).
	 */
	TUniquePtr<FScopedTransaction> DragTransaction;

	/** Drawn while there is no slice image, so a disabled picker still shows its swatch area. */
	FSlateBrush PlaceholderBrush;
};
