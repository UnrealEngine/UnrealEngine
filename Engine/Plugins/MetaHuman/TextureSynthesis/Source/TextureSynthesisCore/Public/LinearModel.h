// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Templates/PimplPtr.h"
#include "Templates/UnrealTemplate.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis
{
class IResourceSource;

/**
 * The plugin's linear texture model: it synthesizes the neutral albedo of one of the model's characters (153 characters
 * at 512 x 512 for the bundled model) at a skin tone picker position. The output is fixed: the same bytes on every
 * supported platform and for every thread count.
 *
 * The model folder holds albedo_HF_0.npy, albedo_LF_0.npy, albedo_LF_model.npy, skin_tones_pca_{mu,S,T}.npy,
 * v1_ranges.npy, yellow_mask.npy and ts_params.json. The whole model stays in memory (about 136 MB for the bundled model).
 *
 * Picker coordinates. The skin tone is given as v_ui, two values in 0 to 1: v_ui[0] selects the first model coefficient
 * and the calibration of the character, v_ui[1] the position inside the cut of the second coefficient. PickerToVUi
 * converts a model picker position (y pointing up) to v_ui. The model applies the v_ui_axis_transform of its
 * ts_params.json itself.
 *
 * The output is BGRA 8-bit, encoded sRGB, alpha 255, each channel trunc(clamp(x, 0, 1) * 255).
 *
 * Init and SynthesizeAlbedo return false and set OutError on invalid input; PickerToVUi and GetSkinTone return false and
 * leave their output unchanged. The class is not copyable. After Init, SynthesizeAlbedo and GetSkinTone only read the
 * model, so they may run on several threads at once.
 */
class FLinearModel
{
public:
	/** The most worker tasks one synthesis uses; a larger NumThreads of Init is clamped to it (the config allows 0 to 64). */
	static constexpr int32 MaxSynthesisThreads = 64;

	UE_API FLinearModel();
	UE_API ~FLinearModel();
	UE_NONCOPYABLE(FLinearModel)

	/**
	 * Reads the model folder, ts_params.json included, from a resource source.
	 * @param ModelFolder  The folder of the model files relative to the source, for example "LinearModel/HT_F_512".
	 * @param NumThreads   0 or less synthesizes on the calling thread; a positive count lets each synthesis use up to
	 *                     that many worker tasks, at most MaxSynthesisThreads. The output does not depend on it.
	 */
	UE_API bool Init(const IResourceSource& Source, const FString& ModelFolder, FString& OutError, int32 NumThreads = 0);

	/** As above, with the loose files of a folder on disk (a folder resource source). */
	UE_API bool Init(const FString& ModelFolder, FString& OutError, int32 NumThreads = 0);
	UE_API bool IsValid() const;

	/** The model version of the loaded ts_params.json (its ts_version, for example "1.3-F"); empty before Init. */
	UE_API FString GetModelVersion() const;

	/** The model version that Init requires: the part of ts_version before the dash ("1.3"). */
	UE_API static FString GetRequiredModelVersion();

	/** True when Init reads a model of this ts_version: it holds a dash, and its part before the dash equals GetRequiredModelVersion(). */
	UE_API static bool IsSupportedModelVersion(const FString& ModelVersion);

	/** The number of characters; HFIndex is valid from 0 to GetNumCharacters() - 1. 0 before Init. */
	UE_API int32 GetNumCharacters() const;

	/** The character id of an HF index in ts_params.json, "chr_0001" for 0; empty for an index outside the range. */
	UE_API FString GetCharacterName(int32 HFIndex) const;

	/** Width and height of the synthesized albedo (512 for the bundled model); 0 before Init. */
	UE_API int32 GetTextureSize() const;

	/** Bytes of the model files that the model holds in memory and reads in place; 0 before Init. */
	UE_API int64 GetAllocatedSize() const;

	/**
	 * A model picker position to v_ui: v_ui = (float(XExact), float(1.0 - YExact)), the subtraction in double.
	 * XExact and YExact are the picker position (x to the right, y up, both 0 to 1), for example FSkinProjection::XExact
	 * and YExact of the skin color projection. False for values outside 0 to 1 or not finite.
	 */
	UE_API static bool PickerToVUi(double XExact, double YExact, FVector2f& OutVUi);

	/** The skin tone of a v_ui: mu + T * v of the model's skin tone PCA, encoded sRGB, unclamped. False before Init or for a v_ui outside 0 to 1. */
	UE_API bool GetSkinTone(const FVector2f& VUi, FLinearColor& OutSkinTone) const;

	/**
	 * Synthesizes the neutral albedo of one character at a v_ui.
	 * @param OutBGRA  GetTextureSize() squared pixels, row-major, FColor (B, G, R, A in memory). Unchanged on failure.
	 */
	UE_API bool SynthesizeAlbedo(int32 HFIndex, const FVector2f& VUi, TArrayView<FColor> OutBGRA, FString& OutError) const;

	/** Row-major RGB floats byte / 255 of a BGRA image: the input of the skin color offset (SkinColor). */
	UE_API static void BGRAToUnitRGB(TConstArrayView<FColor> InBGRA, TArray<float>& OutUnitRGB);

private:
	/** Releases the loaded model; Init calls it first. */
	void Clear();

	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
}

#undef UE_API
