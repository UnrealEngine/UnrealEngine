// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseFontReflection.h"

#include "VerseAssetReflection.h"
#include "ULangUEUtils.h"
#include "VerseAssetsConfig.h"
#include "uLang/Common/Text/VerseStringEscaping.h"

#if WITH_VERSE_COMPILER
namespace verse::FontReflection
{
namespace Private
{
	// Bump when what the reflector writes changes, so cached manifests are regenerated.
	constexpr uint32 FontReflectionVersion = 1;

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
	return HashCombineFast(Private::FontReflectionVersion,
		HashCombineFast(GetTypeHash(Config.PublicVersion), GetTypeHash(Private::GetMinUploadedAtFNVersion(Config))));
}

void FFontFamilyReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output,
	const FInstancedAssetQueryInput& Input) const
{
	Output.AddFragment(
		Verse::AssetReflection::FDefinition{
			.Name = Input.Asset.GetAssetName(Verse::AssetReflection::ESuffix::None),
			.AccessLevel = Input.Asset.GetAccessLevel(),
			.Kind = Verse::AssetReflection::EAssetDeclKind::Value
		},
		[](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			check(Input.Definitions.Num() == 1);
			const Verse::AssetReflection::FDefinition& Definition = Input.Definitions[0];

			Output.Manifest.AppendFormat("%s\n", *Private::FormatAvailableAttribute(Output, Input));
			// font_family is experimental. Marking the value keeps the digest free of experimental-use warnings
			// and passes the status on to the value's users.
			Output.Manifest.AppendFormat("%s@experimental\n", *Input.Indent);
			Output.Manifest.AppendFormat(
				"%s%s:(/Verse.org/Assets:)font_family = MakeAsset((/Verse.org/Assets:)font_family, \"%s\")\n\n",
				*Input.Indent,
				*Definition.GetNameAndAccessAsString(Input),
				*uLang::VerseStringEscaping::EscapeString(FULangConversionUtils::FStringToULangStr(
					Verse::AssetReflection::GetResolvedObjectPathString(Input.Asset))));
		});
}

void FFontFamilyReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output,
	const FInstancedAssetQueryInput& Input) const
{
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

} // namespace verse::FontReflection
#endif // WITH_VERSE_COMPILER
