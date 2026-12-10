// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseTextureReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/ManifestGenerationUtils.h"
#include "ISolarisModule.h"
#include "VerseAssetsConfig.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"

#define LOCTEXT_NAMESPACE "VerseTextureReflection"

#if WITH_VERSE_COMPILER
namespace verse::TextureReflection
{

FTextureReflection::FTextureReflection(const FString& AssetTypeName)
	: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
{
	bCanReflectWithoutSceneGraph = true;
}

bool FTextureReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	if (Input.bProjectRequiresInternalAPI)
	{
		return true;
	}

	if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(GetAssetTypeName()))
	{
		return FoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
	}

	return false;
}

void FTextureReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FTextureReflection::QueryInstancedAsset);

	int32 Width = 0;
	int32 Height = 0;
	verse::VerseAssetsReflection::TryParseTextureDimensions(Input.Asset.Data, Width, Height);

	Output.AddFragment(
		Verse::AssetReflection::FDefinition{
			.Name = Input.Asset.GetAssetName(Verse::AssetReflection::ESuffix::None),
			.AccessLevel = Input.Asset.GetAccessLevel()
		},
		[Width, Height](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			check(Input.Definitions.Num() == 1);
			const Verse::AssetReflection::FDefinition& Definition = Input.Definitions[0];
			const uLang::CUTF8String MakeCall = verse::VerseAssetsReflection::FormatMakeTextureAssetCall(
				Input.Asset.GetObjectPathString(), Width, Height);
			Output.Manifest.AppendFormat(
				"%s%s:(/Verse.org/Assets:)texture = %s\n\n",
				*Input.Indent,
				Definition.GetNameAndAccessAsString(Input).AsCString(),
				*MakeCall);
		});
}

void FTextureReflection::AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	if (VerseFN::UploadedAtFNVersion::EnableAdditionalRedirectorAliases(Input.VerseUploadedAtFNVersion))
	{
		Output.AddRedirectorAliasFragment({ .Type = TEXT("(/Verse.org/Assets:)texture") });
	}
}

} // namespace verse::TextureReflection
#endif // WITH_VERSE_COMPILER

#undef LOCTEXT_NAMESPACE