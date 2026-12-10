// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseFontReflection.h"

#include "Assets/VerseFontFamily.h"
#include "Engine/Font.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ObjectRedirector.h"
#include "VerseAssetReflection.h"
#include "ULangUEUtils.h"
#include "VerseAssetsConfig.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/VerseStringEscaping.h"

#if WITH_VERSE_COMPILER
namespace verse::FontReflection
{
namespace Private
{
	// Bump when what the reflector writes changes, so cached manifests are regenerated.
	constexpr uint32 FontReflectionVersion = 2;

	// Solaris's per-asset manifest DDC keys a value on the font's package alone, and has no way for a reflector to add
	// the face packages it reads. With the DDC on, faces saved elsewhere are therefore not read, so a cached value
	// cannot go stale when only a face package changes.
	bool IsManifestDDCEnabled()
	{
		const IConsoleVariable* Variable =
			IConsoleManager::Get().FindConsoleVariable(TEXT("Valkyrie.EnableVerseAssetReflectionDDC"));
		return Variable && Variable->GetBool();
	}

	// Offline (pre-rendered) fonts cannot be laid out by Slate text, so they get no font_family value.
	const UFont* FindRuntimeFont(const Verse::AssetReflection::FAsset& Asset)
	{
		// Without Scene Graph a redirector is reflected as the font it points to; its path loads the redirector.
		const UFont* Font = Cast<UFont>(UObjectRedirector::ResolveDestination(Asset.LoadObject<UObject>()));
		return Font && Font->FontCacheType == EFontCacheType::Runtime ? Font : nullptr;
	}

	// font_family is available from 45.00.
	constexpr uint32 FontFamilyAvailableAtFNVersion = 4500;

	// A project that does not list font_family in VerseAssetsConfig reflects it from the version the type is
	// available at, rather than never: dropping the values would leave its fonts out of the digest.
	const FVerseAssetConfig& GetFontFamilyConfig(const FVerseAssetConfig* Config)
	{
		static const FVerseAssetConfig Unlisted = []
		{
			FVerseAssetConfig Config;
			Config.PublicVersion = FontFamilyAvailableAtFNVersion;
			Config.MinUploadedAtFNVersion = FontFamilyAvailableAtFNVersion;
			return Config;
		}();
		return Config ? *Config : Unlisted;
	}

	const FVerseAssetConfig& GetFontFamilyConfig(const Verse::AssetReflection::FAsset& Asset)
	{
		return GetFontFamilyConfig(Asset.AssetTypeConfig);
	}

	// A configured gate before 45.00 cannot take effect: font_family does not exist earlier.
	uint32 GetMinUploadedAtFNVersion(const FVerseAssetConfig& Config)
	{
		return FMath::Max(FontFamilyAvailableAtFNVersion, Config.MinUploadedAtFNVersion);
	}

	uint32 GetMinUploadedAtFNVersion(const Verse::AssetReflection::FAsset& Asset)
	{
		return GetMinUploadedAtFNVersion(GetFontFamilyConfig(Asset));
	}

	// Projects with internal API access, the only ones that get font values, skip the PublicVersion check in the
	// generic reflection, so it is made here. Earlier digests get no font lines: a package uploaded before 45.00
	// cannot name font_family, even in a definition gated at 45.00.
	bool IsReflectedAtUploadedFNVersion(const Verse::AssetReflection::FInstancedAssetQueryInput& Input)
	{
		return GetFontFamilyConfig(Input.Asset).IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion)
			&& Input.VerseUploadedAtFNVersion >= GetMinUploadedAtFNVersion(Input.Asset);
	}

	// The value is gated where font_family is available.
	uLang::CUTF8String FormatAvailableAttribute(Verse::AssetReflection::FInstancedAssetReflectionOutput& Output,
		const Verse::AssetReflection::FInstancedAssetReflectionInput& Input)
	{
		Output.UsingPaths.Add("/Verse.org/Native");
		Output.DependencyPackages.Add("Verse/Verse");
		return uLang::CUTF8String("%s@available{MinUploadedAtFNVersion := %u}",
			*Input.Indent, GetMinUploadedAtFNVersion(Input.Asset));
	}
}

FFontFamilyReflection::FFontFamilyReflection(const FString& InAssetTypeName)
	: AssetTypeName(InAssetTypeName)
{
}

bool FFontFamilyReflection::Query(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	// font_family is <epic_internal>: a project without internal API access could not compile a value of that type.
	// A font that is not reflected must not take part in the manifest at all: once queried in, it still claims its
	// folders as modules, and those can conflict with same-named assets.
	if (!Input.bProjectRequiresInternalAPI || !Private::IsReflectedAtUploadedFNVersion(Input))
	{
		return false;
	}
	// An offline font gets no value, and a redirector to one no alias. The cache type is not in the asset registry, so
	// the font is loaded here; reflecting its value would load it anyway.
	if (!Private::FindRuntimeFont(Input.Asset))
	{
		return false;
	}

	// Under Scene Graph a renamed font keeps its old name as an alias of the value at the new path. Without it a
	// redirector is reflected as a value like any font.
	if (Input.bIsRedirector)
	{
		AddRedirectorFragments(Output, Input);
	}
	else
	{
		QueryInstancedAsset(Output, Input);
	}
	return true;
}

uint32 FFontFamilyReflection::GetReflectionConfigHash() const
{
	// The manifest cache key covers neither the configured PublicVersion nor the gate as the reflector applies it,
	// and Query depends on both.
	const FVerseAssetConfig& Config =
		Private::GetFontFamilyConfig(GetDefault<UVerseAssetsConfig>()->GetAssetConfig(AssetTypeName));
	const uint32 ProbeBit = UE::VerseAssets::Fonts::IsFreeTypeProbeAvailable() ? 1u : 0u;
	return HashCombineFast(HashCombineFast(Private::FontReflectionVersion, ProbeBit),
		HashCombineFast(GetTypeHash(Config.PublicVersion), GetTypeHash(Private::GetMinUploadedAtFNVersion(Config))));
}

void FFontFamilyReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output,
	const FInstancedAssetQueryInput& Input) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FFontFamilyReflection::QueryInstancedAsset);

	Output.PreloadAsset(Input.Asset.Data);
	Output.AddFragment(
		Verse::AssetReflection::FDefinition{
			.Name = Input.Asset.GetAssetName(Verse::AssetReflection::ESuffix::None),
			.AccessLevel = Input.Asset.GetAccessLevel(),
			.Kind = Verse::AssetReflection::EAssetDeclKind::Value
		},
		[](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			using namespace UE::VerseAssets::Fonts;

			check(Input.Definitions.Num() == 1);
			const Verse::AssetReflection::FDefinition& Definition = Input.Definitions[0];
			const FString ObjectPath = Verse::AssetReflection::GetResolvedObjectPathString(Input.Asset);

			// Query only accepts runtime fonts; this guards against the font failing to load since.
			const UFont* Font = Private::FindRuntimeFont(Input.Asset);
			if (!Font)
			{
				return;
			}

			const bool bFontPackageOnly = Private::IsManifestDDCEnabled();
			const EFontProbe Probe = bFontPackageOnly ? EFontProbe::FreeTypeFontPackageOnly : EFontProbe::FreeType;
			const FFontFamilyDesc Desc = DescribeFontFamily(*Font, Probe);
			const bool bHasUnknownMetrics =
				Desc.Faces.ContainsByPredicate([](const FFontFaceDesc& Face) { return !Face.Metrics.IsKnown(); });
			if (!IsFreeTypeProbeAvailable())
			{
				Output.DigestNotes.AppendFormat(
					"%s# Font %s: this build cannot read font files; "
					"face attributes come from entry names and metrics from the default font family\n",
					*Input.Indent, TCHAR_TO_UTF8(*ObjectPath));
			}
			else if (bHasUnknownMetrics && bFontPackageOnly)
			{
				Output.DigestNotes.AppendFormat(
					"%s# Font %s: the manifest DDC is on, so faces saved outside the font's package are not read; "
					"their attributes come from entry names and metrics from the default font family\n",
					*Input.Indent, TCHAR_TO_UTF8(*ObjectPath));
			}
			else if (bHasUnknownMetrics)
			{
				Output.DigestNotes.AppendFormat(
					"%s# Font %s: some faces have no readable font data; "
					"their metrics come from the default font family\n",
					*Input.Indent, TCHAR_TO_UTF8(*ObjectPath));
			}

			Output.Manifest.AppendFormat("%s\n", *Private::FormatAvailableAttribute(Output, Input));
			// font_family is experimental. Marking the value keeps the digest free of experimental-use warnings
			// and passes the status on to the value's users.
			Output.Manifest.AppendFormat("%s@experimental\n", *Input.Indent);
			Output.Manifest.AppendFormat("%s%s:(/Verse.org/Assets:)font_family = %s\n\n",
				*Input.Indent,
				*Definition.GetNameAndAccessAsString(Input),
				*FormatMakeFontFamilyAssetCall(ObjectPath, Desc));
		});
}

void FFontFamilyReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output,
	const FInstancedAssetQueryInput& Input) const
{
	Output.PreloadAsset(Input.Asset.Data);
	const int32 FirstAliasFragment = Output.Fragments.Num();
	// A font is reflected as a typed value, not a class, so the alias is typed like the value it names.
	Output.AddRedirectorAliasFragment(
		FInstancedAssetQueryOutput::FAliasParams{ .Type = TEXT("(/Verse.org/Assets:)font_family") });
	for (int32 Index = FirstAliasFragment; Index < Output.Fragments.Num(); ++Index)
	{
		FInstancedAssetQueryOutput::FFragmentFunction BaseAlias = MoveTemp(Output.Fragments[Index].Function);
		Output.Fragments[Index].Function = [Alias = MoveTemp(BaseAlias)](FInstancedAssetReflectionOutput& Output,
			const FInstancedAssetReflectionInput& Input)
		{
			// The generic alias is gated by the config's MinUploadedAtFNVersion, which may be missing or earlier than
			// the value's gate, so it is written from a config gated like the value.
			FVerseAssetConfig GatedConfig = Private::GetFontFamilyConfig(Input.Asset);
			GatedConfig.MinUploadedAtFNVersion = Private::GetMinUploadedAtFNVersion(Input.Asset);
			const Verse::AssetReflection::FAsset GatedAsset{ .Data = Input.Asset.Data, .Type = Input.Asset.Type,
				.RedirectorTarget = Input.Asset.RedirectorTarget, .AssetTypeConfig = &GatedConfig };
			const FInstancedAssetReflectionInput GatedInput{ .Asset = GatedAsset, .Definitions = Input.Definitions,
				.AssetsConfig = Input.AssetsConfig, .PackageVersePath = Input.PackageVersePath,
				.ReservedWords = Input.ReservedWords, .VerseUploadedAtFNVersion = Input.VerseUploadedAtFNVersion,
				.CurrentPath = Input.CurrentPath, .Indent = Input.Indent, .RootModule = Input.RootModule,
				.bIsValidModulePath = Input.bIsValidModulePath,
				.bProjectRequiresInternalAPI = Input.bProjectRequiresInternalAPI,
				.bIsSceneGraphEnabled = Input.bIsSceneGraphEnabled,
				.bIsSceneGraphAnimationEnabled = Input.bIsSceneGraphAnimationEnabled,
				.bIsSkeletalMeshAsComponentEnabled = Input.bIsSkeletalMeshAsComponentEnabled,
				.bDefsInClasses = Input.bDefsInClasses };

			// The alias names an experimental value, so it is marked like the value. The alias text starts with a
			// newline, which ends the attribute's line.
			Output.Redirectors.AppendFormat("\n%s@experimental", *Input.Indent);
			Alias(Output, GatedInput);
		};
	}
}

uLang::CUTF8String FormatFontFaceDesc(const UE::VerseAssets::Fonts::FFontFaceDesc& Face, const char* TypeQualifier)
{
	using namespace UE::VerseAssets::Fonts;

	auto FormatFloat = [](float Value)
	{
		return FULangConversionUtils::FStringToULangStr(FString::SanitizeFloat(Value));
	};

	return uLang::CUTF8String(
		"%sfont_face_desc{TypefaceName := \"%s\", Weight := %s, Italic := %s, Width := %s, "
		"UnitsPerEm := %d, LineHeight := %d, CapHeight := %d, ExHeight := %d, ZeroAdvance := %d}",
		TypeQualifier,
		*uLang::VerseStringEscaping::EscapeString(FULangConversionUtils::FNameToULangStr(Face.TypefaceName)),
		*FormatFloat(Face.Weight),
		Face.Style == EVerseFontStyle::Italic ? "true" : "false",
		*FormatFloat(Face.Width),
		Face.Metrics.UnitsPerEm,
		Face.Metrics.LineHeight,
		Face.Metrics.CapHeight,
		Face.Metrics.ExHeight,
		Face.Metrics.ZeroAdvance);
}

uLang::CUTF8String FormatMakeFontFamilyAssetCall(const FString& AssetPath,
	const UE::VerseAssets::Fonts::FFontFamilyDesc& Desc)
{
	uLang::CUTF8StringBuilder Builder;
	Builder.AppendFormat("(/Verse.org/Assets:)MakeFontFamilyAsset((/Verse.org/Assets:)font_family, \"%s\", array{",
		*uLang::VerseStringEscaping::EscapeString(FULangConversionUtils::FStringToULangStr(AssetPath)));
	for (int32 Index = 0; Index < Desc.Faces.Num(); ++Index)
	{
		if (Index > 0)
		{
			Builder.Append(", ");
		}
		Builder.Append(FormatFontFaceDesc(Desc.Faces[Index], "(/Verse.org/Assets:)"));
	}
	Builder.Append("})");
	return Builder.MoveToString();
}

} // namespace verse::FontReflection
#endif // WITH_VERSE_COMPILER
