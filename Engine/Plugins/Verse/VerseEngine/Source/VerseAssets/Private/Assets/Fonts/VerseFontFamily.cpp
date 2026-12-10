// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseFontFamily.h"
#include "Assets/Fonts/EngineFontFamilies.h"

#include "Containers/Map.h"
#include "Engine/Font.h"
#include "Fonts/CompositeFont.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"

#if VERSEASSETS_WITH_FONT_PROBE
THIRD_PARTY_INCLUDES_START
#include "ft2build.h"
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
THIRD_PARTY_INCLUDES_END
#endif

namespace UE::VerseAssets::Fonts
{
namespace Private
{
	// MakeFontFamilyAsset runs inside a closed AutoRTFM transaction, where a plain FRWLock is a fatal hazard.
	FTransactionallySafeRWLock GFontFamilyRegistryLock;
	TMap<FName, TSharedRef<const FFontFamilyDesc>> GFontFamilyRegistry;
	uint32 GFontFamilyRegistryGeneration = 0;

	/**
	 * The registry key of a font path: its FSoftObjectPath form, naming the package's main asset when only a package is
	 * given.
	 */
	FName MakeRegistryKey(FName ObjectPath)
	{
		FSoftObjectPath Path(ObjectPath.ToString());
		if (Path.IsNull())
		{
			return NAME_None;
		}
		// A package path loads the asset named after the package, so both forms name the same font.
		if (Path.GetAssetFName().IsNone())
		{
			const FName PackageName = Path.GetLongPackageFName();
			Path = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(FPackageName::GetShortName(PackageName))));
		}
		return FName(Path.ToString());
	}

#if VERSEASSETS_WITH_FONT_PROBE
	/** The engine's Slate font folder, which every build ships with. FCoreStyle's default font names files in it. */
	bool IsEngineSlateFontFile(const FString& Filename)
	{
		static const FString SlateFontDirectory =
			FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir() / TEXT("Slate") / TEXT("Fonts"));
		return FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), SlateFontDirectory);
	}

	/**
	 * Reads the font bytes of a .ufont file under mounted content or of a font file in the engine's Slate font folder,
	 * so the digest never depends on files outside the project and the engine. A cooked .ufont holds serialized
	 * FFontFaceData, whose data size must fit the file; a raw font file is read as is.
	 */
	bool ReadFontFile(const FString& Filename, TArray<uint8>& OutBytes)
	{
		FString PackageName;
		const bool bIsMountedUFont = Filename.EndsWith(TEXT(".ufont"))
			&& FPackageName::TryConvertFilenameToLongPackageName(Filename, PackageName)
			&& FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots*/ true);
		if (!bIsMountedUFont && !IsEngineSlateFontFile(Filename))
		{
			return false;
		}
		const TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Filename));
		if (!File)
		{
			return false;
		}
		const int64 FileSize = File->Size();
		int64 Offset = 0;
		int64 Size = FileSize;
		bool bHasPreprocessedGeometry = false;
		uint8 Header[4] = {};
		const bool bIsRawFontData = FileSize >= static_cast<int64>(sizeof(Header))
			&& File->Read(Header, sizeof(Header)) && FFontFaceData::IsRawFontData(Header, sizeof(Header));
		if (!bIsRawFontData && !FFontFaceData::ReadCookedLayout(*File, Offset, Size, bHasPreprocessedGeometry))
		{
			return false;
		}
		if (Size <= 0 || Size > MAX_int32 || !File->Seek(Offset))
		{
			return false;
		}
		OutBytes.SetNumUninitialized(static_cast<int32>(Size));
		return File->Read(OutBytes.GetData(), Size);
	}

	bool IsSavedInPackageOf(const FFontData& FontData, const UFont& Font)
	{
		const UObject* FaceAsset = FontData.GetFontFaceAsset();
		return FaceAsset && FaceAsset->GetPackage() == Font.GetPackage();
	}

	/** Reads attributes and metrics the entry name left undefined from the face itself. */
	class FFreeTypeFaceProbe
	{
	public:
		FFreeTypeFaceProbe()
		{
			if (FT_Init_FreeType(&Library) != 0)
			{
				Library = nullptr;
			}
		}

		~FFreeTypeFaceProbe()
		{
			if (Library)
			{
				FT_Done_FreeType(Library);
			}
		}

		bool Probe(const FFontData& FontData, bool bAllowAscentDescentOverride, TOptional<float>& Weight,
			TOptional<EVerseFontStyle>& Style, TOptional<float>& Width, FFontFaceMetrics& OutMetrics) const
		{
			if (!Library)
			{
				return false;
			}

			TArray<uint8> FileBytes;
			const TArray<uint8>* Bytes = nullptr;
			const FFontFaceDataConstPtr FaceData = FontData.GetFontFaceData();
			if (FaceData.IsValid() && FaceData->HasData())
			{
				Bytes = &FaceData->GetData();
			}
			else if (ReadFontFile(FontData.GetFontFilename(), FileBytes))
			{
				Bytes = &FileBytes;
			}
			if (!Bytes || Bytes->IsEmpty())
			{
				return false;
			}

			FT_Face Face = nullptr;
			const FT_Long FaceIndex = FontData.GetSubFaceIndex();
			const FT_Long NumBytes = static_cast<FT_Long>(Bytes->Num());
			if (FT_New_Memory_Face(Library, Bytes->GetData(), NumBytes, FaceIndex, &Face) != 0 || !Face)
			{
				return false;
			}
			ON_SCOPE_EXIT { FT_Done_Face(Face); };

			const TT_OS2* OS2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(Face, FT_SFNT_OS2));
			const bool bHasOS2 = OS2 && OS2->version != 0xFFFF;
			if (bHasOS2)
			{
				if (!Weight.IsSet() && OS2->usWeightClass > 0)
				{
					// Some old fonts store 1-9 rather than 100-900.
					const int32 WeightClass = OS2->usWeightClass < 10 ? OS2->usWeightClass * 100 : OS2->usWeightClass;
					Weight = static_cast<float>(FMath::Clamp(WeightClass, 1, 1000));
				}
				if (!Width.IsSet() && OS2->usWidthClass >= 1 && OS2->usWidthClass <= 9)
				{
					static constexpr float WidthClasses[] =
						{ 0.5f, 0.625f, 0.75f, 0.875f, 1.f, 1.125f, 1.25f, 1.5f, 2.f };
					Width = WidthClasses[OS2->usWidthClass - 1];
				}
				constexpr FT_UShort ItalicBit = 1 << 0;
				constexpr FT_UShort ObliqueBit = 1 << 9;
				if (!Style.IsSet() && (OS2->fsSelection & (ItalicBit | ObliqueBit)) != 0)
				{
					Style = EVerseFontStyle::Italic;
				}
			}
			if (Face->style_name)
			{
				ApplyNameTokens(FString(UTF8_TO_TCHAR(Face->style_name)), Weight, Style, Width);
			}
			if (!Style.IsSet() && (Face->style_flags & FT_STYLE_FLAG_ITALIC) != 0)
			{
				Style = EVerseFontStyle::Italic;
			}
			if (!Weight.IsSet() && (Face->style_flags & FT_STYLE_FLAG_BOLD) != 0)
			{
				Weight = 700.f;
			}

			if (!FT_IS_SCALABLE(Face) || Face->units_per_EM == 0)
			{
				return true;
			}

			FFontFaceMetrics Metrics;
			Metrics.UnitsPerEm = Face->units_per_EM;

			// Must match the line height Slate lays out (FreeTypeUtils::GetHeight and FFreeTypeFace::GetScaledHeight).
			const bool bUseMetrics = FontData.GetLayoutMethod() == EFontLayoutMethod::Metrics;
			const bool bAscentOverridden = bAllowAscentDescentOverride && FontData.IsAscendOverridden();
			const bool bDescentOverridden = bAllowAscentDescentOverride && FontData.IsDescendOverridden();
			if (bAscentOverridden || bDescentOverridden)
			{
				// FFreeTypeFace::OverrideAscent/OverrideDescent store the value as 26.6 fixed point
				// and scale it like a design-unit value, so one step is 64 units.
				const int32 Ascent = bAscentOverridden
					? FontData.GetAscendOverriddenValue() * 64
					: static_cast<int32>(bUseMetrics ? Face->ascender : Face->bbox.yMax);
				const int32 Descent = bDescentOverridden
					? FontData.GetDescendOverriddenValue() * 64
					: static_cast<int32>(bUseMetrics ? Face->descender : Face->bbox.yMin);
				Metrics.LineHeight = Ascent - Descent;
			}
			else
			{
				Metrics.LineHeight = static_cast<int32>(bUseMetrics ? Face->height : Face->bbox.yMax - Face->bbox.yMin);
			}

			auto GetGlyphMetric = [Face](FT_ULong Char, bool bAdvance) -> int32
			{
				if (FT_Get_Char_Index(Face, Char) == 0
					|| FT_Load_Char(Face, Char, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) != 0)
				{
					return 0;
				}
				const FT_Glyph_Metrics& GlyphMetrics = Face->glyph->metrics;
				return static_cast<int32>(bAdvance ? GlyphMetrics.horiAdvance : GlyphMetrics.horiBearingY);
			};

			// OS/2 version 2 added sCapHeight and sxHeight.
			Metrics.CapHeight = bHasOS2 && OS2->version >= 2 && OS2->sCapHeight > 0
				? OS2->sCapHeight
				: GetGlyphMetric('H', false);
			Metrics.ExHeight = bHasOS2 && OS2->version >= 2 && OS2->sxHeight > 0
				? OS2->sxHeight
				: GetGlyphMetric('x', false);
			Metrics.ZeroAdvance = GetGlyphMetric('0', true);

			if (Metrics.CapHeight <= 0)
			{
				Metrics.CapHeight = FMath::RoundToInt32(Metrics.UnitsPerEm * FallbackCapHeightRatio);
			}
			if (Metrics.ExHeight <= 0)
			{
				Metrics.ExHeight = FMath::RoundToInt32(Metrics.UnitsPerEm * FallbackExHeightRatio);
			}
			if (Metrics.ZeroAdvance <= 0)
			{
				Metrics.ZeroAdvance = FMath::RoundToInt32(Metrics.UnitsPerEm * FallbackZeroAdvanceRatio);
			}

			OutMetrics = Metrics;
			return true;
		}

	private:
		FT_Library Library = nullptr;
	};
#endif // VERSEASSETS_WITH_FONT_PROBE
} // namespace Private

FFontFamilyDesc DescribeFontFamily(const UFont& Font, EFontProbe Probe)
{
	FFontFamilyDesc Desc;
	if (Font.FontCacheType != EFontCacheType::Runtime)
	{
		return Desc;
	}
	const FCompositeFont* CompositeFont = Font.GetCompositeFont();
	if (!CompositeFont)
	{
		return Desc;
	}

#if VERSEASSETS_WITH_FONT_PROBE
	TOptional<Private::FFreeTypeFaceProbe> FreeTypeProbe;
	if (Probe != EFontProbe::NamesOnly)
	{
		FreeTypeProbe.Emplace();
	}
#endif

	Desc.Faces.Reserve(CompositeFont->DefaultTypeface.Fonts.Num());
	for (const FTypefaceEntry& Entry : CompositeFont->DefaultTypeface.Fonts)
	{
		// An entry with no font assigned has nothing Slate can render;
		// left out, a request for its weight matches a face that does.
		if (!Entry.Font.HasFont())
		{
			continue;
		}
		TOptional<float> Weight;
		TOptional<EVerseFontStyle> Style;
		TOptional<float> Width;
		ApplyNameTokens(Entry.Name.ToString(), Weight, Style, Width);

		FFontFaceDesc& Face = Desc.Faces.AddDefaulted_GetRef();
		Face.TypefaceName = Entry.Name;
#if VERSEASSETS_WITH_FONT_PROBE
		if (FreeTypeProbe.IsSet()
			&& (Probe != EFontProbe::FreeTypeFontPackageOnly || Private::IsSavedInPackageOf(Entry.Font, Font)))
		{
			FreeTypeProbe->Probe(Entry.Font, CompositeFont->IsAscentDescentOverrideEnabled(), Weight, Style, Width,
				Face.Metrics);
		}
#endif
		Face.Weight = Weight.Get(400.f);
		Face.Style = Style.Get(EVerseFontStyle::Normal);
		Face.Width = Width.Get(1.f);
	}
	return Desc;
}

bool IsFreeTypeProbeAvailable()
{
	return VERSEASSETS_WITH_FONT_PROBE != 0;
}

void RegisterFontFamily(FName ObjectPath, TSharedRef<const FFontFamilyDesc> Desc)
{
	const FName Key = Private::MakeRegistryKey(ObjectPath);
	UE::TWriteScopeLock WriteLock(Private::GFontFamilyRegistryLock);
	Private::GFontFamilyRegistry.Add(Key, MoveTemp(Desc));
	++Private::GFontFamilyRegistryGeneration;
}

TSharedPtr<const FFontFamilyDesc> FindRegisteredFontFamily(FName ObjectPath)
{
	const FName Key = Private::MakeRegistryKey(ObjectPath);
	UE::TReadScopeLock ReadLock(Private::GFontFamilyRegistryLock);
	if (const TSharedRef<const FFontFamilyDesc>* Found = Private::GFontFamilyRegistry.Find(Key))
	{
		return *Found;
	}
	return nullptr;
}

uint32 GetFontFamilyRegistryGeneration()
{
	UE::TReadScopeLock ReadLock(Private::GFontFamilyRegistryLock);
	return Private::GFontFamilyRegistryGeneration;
}

FFontFamilyDesc GetEngineFontFamilyDesc(FName ObjectPath)
{
	auto MakeFace = [](const TCHAR* Name, float Weight, EVerseFontStyle Style, int32 UnitsPerEm, int32 LineHeight,
		int32 CapHeight, int32 ExHeight, int32 ZeroAdvance)
	{
		FFontFaceDesc Face;
		Face.TypefaceName = FName(Name);
		Face.Weight = Weight;
		Face.Style = Style;
		Face.Metrics = FFontFaceMetrics{ UnitsPerEm, LineHeight, CapHeight, ExHeight, ZeroAdvance };
		return Face;
	};

	// What the FreeType probe reads from the engine fonts, as Slate lays them out; builds without the probe use these.
	// System.Verse.Fonts.EngineFontTables fails when a font update leaves them behind.
	FFontFamilyDesc Desc;
	if (ObjectPath == GetDefaultFontFamilyPath())
	{
		Desc.Faces =
		{
			MakeFace(TEXT("Regular"), 400.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1153),
			MakeFace(TEXT("Bold"), 700.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1175),
			MakeFace(TEXT("Italic"), 400.f, EVerseFontStyle::Italic, 2048, 2400, 1456, 1082, 1153),
			MakeFace(TEXT("Bold Italic"), 700.f, EVerseFontStyle::Italic, 2048, 2400, 1456, 1082, 1175),
			MakeFace(TEXT("Light"), 300.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1135),
		};
	}
	else if (ObjectPath == GetDefaultMonospaceFontFamilyPath())
	{
		Desc.Faces =
		{
			MakeFace(TEXT("Default"), 400.f, EVerseFontStyle::Normal, 2048, 2384, 1462, 1098, 1229),
		};
	}
	return Desc;
}

void RegisterEngineFontFamilies()
{
	for (const FName ObjectPath : { GetDefaultFontFamilyPath(), GetDefaultMonospaceFontFamilyPath() })
	{
		RegisterFontFamily(ObjectPath, MakeShared<const FFontFamilyDesc>(GetEngineFontFamilyDesc(ObjectPath)));
	}
}

FName GetDefaultFontFamilyPath()
{
	static const FName Path(TEXT("/Engine/EngineFonts/Roboto.Roboto"));
	return Path;
}

FName GetDefaultMonospaceFontFamilyPath()
{
	static const FName Path(TEXT("/Engine/EngineFonts/DroidSansMono.DroidSansMono"));
	return Path;
}

} // namespace UE::VerseAssets::Fonts
