// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringFwd.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class UFont;

namespace UE::VerseAssets::Fonts
{

enum class EVerseFontStyle : uint8
{
	Normal,
	Italic,
};

/** Face metrics in font design units. UnitsPerEm == 0 means the metrics are unknown. */
struct FFontFaceMetrics
{
	int32 UnitsPerEm = 0;
	int32 LineHeight = 0;
	int32 CapHeight = 0;
	int32 ExHeight = 0;
	int32 ZeroAdvance = 0;

	bool IsKnown() const { return UnitsPerEm > 0; }

	bool operator==(const FFontFaceMetrics&) const = default;
};

/** Proportions of em assumed for faces without the glyphs the metrics are measured on. */
inline constexpr double FallbackCapHeightRatio = 0.7;
inline constexpr double FallbackExHeightRatio = 0.5;
inline constexpr double FallbackZeroAdvanceRatio = 0.5;
/** Line height of the fallback metrics, as a proportion of em. */
inline constexpr double FallbackLineHeightRatio = 1.2;

/** Metrics for a face nothing is known about, in a 1000-unit em. */
inline FFontFaceMetrics MakeFallbackFontFaceMetrics()
{
	constexpr int32 UnitsPerEm = 1000;
	FFontFaceMetrics Metrics;
	Metrics.UnitsPerEm = UnitsPerEm;
	Metrics.LineHeight = static_cast<int32>(UnitsPerEm * FallbackLineHeightRatio + 0.5);
	Metrics.CapHeight = static_cast<int32>(UnitsPerEm * FallbackCapHeightRatio + 0.5);
	Metrics.ExHeight = static_cast<int32>(UnitsPerEm * FallbackExHeightRatio + 0.5);
	Metrics.ZeroAdvance = static_cast<int32>(UnitsPerEm * FallbackZeroAdvanceRatio + 0.5);
	return Metrics;
}

/** One entry of a font family's default typeface, with the attributes font matching selects by. */
struct FFontFaceDesc
{
	/** FTypefaceEntry::Name; the name FSlateFontInfo::TypefaceFontName selects. */
	FName TypefaceName;
	/** Weight, 1-1000: 400 is regular, 700 is bold. */
	float Weight = 400.f;
	EVerseFontStyle Style = EVerseFontStyle::Normal;
	/** Proportion of the normal width (0.75 = condensed, 1.0 = normal). */
	float Width = 1.f;
	FFontFaceMetrics Metrics;

	bool operator==(const FFontFaceDesc&) const = default;
};

struct FFontFamilyDesc
{
	TArray<FFontFaceDesc> Faces;

	bool operator==(const FFontFamilyDesc&) const = default;
};

enum class EFontProbe : uint8
{
	/** Entry names only; never touches face data. */
	NamesOnly,
	/**
	 * Entry names, then the face's OS/2 table and outline metrics.
	 * Only in editor builds of non-server targets that compile FreeType.
	 */
	FreeType,
	/**
	 * FreeType, but only for face data saved in the font's own package. Faces in other packages and font files get
	 * entry names only, so the description changes only when the font's package does.
	 */
	FreeTypeFontPackageOnly,
};

/**
 * Applies the weight, style and width tokens found in a typeface entry name ("Bold Italic", "SemiBoldCondensed").
 * Only the trailing words that are all tokens count, as a family name before them can hold one too ("Black Ops One").
 * Only attributes the name defines and that are not set yet are set; the last token of each kind wins.
 */
VERSEASSETS_API void ApplyNameTokens(FStringView Name, TOptional<float>& OutWeight,
	TOptional<EVerseFontStyle>& OutStyle, TOptional<float>& OutWidth);

/**
 * Describes the faces of the font's default typeface; empty for an offline (pre-rendered) font.
 * Sub-typefaces and the fallback typeface cover scripts, not faces, and are not listed.
 */
VERSEASSETS_API FFontFamilyDesc DescribeFontFamily(const UFont& Font, EFontProbe Probe);

/**
 * True when the FreeType probe is compiled into this build:
 * editor builds of non-server targets that compile FreeType.
 */
VERSEASSETS_API bool IsFreeTypeProbeAvailable();

/**
 * Records the baked face table of a font family; called by MakeFontFamilyAsset and at module startup for the engine
 * default families. Later registrations of the same font replace earlier ones. Safe inside AutoRTFM transactions: an
 * aborted registration leaves the registry as it was.
 * Paths are keyed in their FSoftObjectPath form, and a package path ("/Game/Fonts/Sans") names the asset of the same
 * name ("/Game/Fonts/Sans.Sans"), as loading does, so either form registers and finds the same font.
 */
VERSEASSETS_API void RegisterFontFamily(FName ObjectPath, TSharedRef<const FFontFamilyDesc> Desc);

/** The face table registered for the UFont at ObjectPath (e.g. "/Engine/EngineFonts/Roboto.Roboto"), if any. */
VERSEASSETS_API TSharedPtr<const FFontFamilyDesc> FindRegisteredFontFamily(FName ObjectPath);

/**
 * Increases with every RegisterFontFamily call, so caches derived from registered tables can tell when they are stale.
 */
VERSEASSETS_API uint32 GetFontFamilyRegistryGeneration();

/**
 * The face tables of the families DefaultFontFamily and DefaultMonospaceFontFamily name, as the FreeType probe reads
 * them from the engine fonts. Empty for any other path.
 * Registered at module startup because those values are made with MakeAsset, which bakes nothing.
 */
VERSEASSETS_API FFontFamilyDesc GetEngineFontFamilyDesc(FName ObjectPath);

/** Object paths of the engine default families that DefaultFontFamily and DefaultMonospaceFontFamily name. */
VERSEASSETS_API FName GetDefaultFontFamilyPath();
VERSEASSETS_API FName GetDefaultMonospaceFontFamilyPath();

} // namespace UE::VerseAssets::Fonts
