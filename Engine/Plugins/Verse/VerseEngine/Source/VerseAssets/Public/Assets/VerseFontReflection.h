// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISolarisModule.h"

#if WITH_VERSE_COMPILER
#include "uLang/Common/Text/UTF8String.h"
#endif

namespace UE::VerseAssets::Fonts
{
	struct FFontFaceDesc;
	struct FFontFamilyDesc;
}

namespace verse::FontReflection
{
#if WITH_VERSE_COMPILER
	/**
	 * Reflects each runtime UFont as a font_family value whose face table and metrics are baked into the digest,
	 * for projects with internal API access only.
	 * font_family is available from 45.00, so values are gated at 45.00 at the earliest, also when the project does
	 * not list the type in VerseAssetsConfig. Query returns false for a font that is not reflected, so it takes no
	 * part in the manifest's module paths either.
	 */
	struct FFontFamilyReflection : public Verse::AssetReflection::IInstancedAsset
	{
		explicit FFontFamilyReflection(const FString& InAssetTypeName);
		~FFontFamilyReflection() override = default;

		virtual const FString& GetAssetTypeName() const override { return AssetTypeName; }
		virtual bool Query(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;
		virtual uint32 GetReflectionConfigHash() const override;

	private:
		void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const;
		void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const;

		FString AssetTypeName;
	};

	/**
	 * Formats one face as a font_face_desc archetype.
	 * TypeQualifier (e.g. "(/Verse.org/Assets:)") is prepended to the type name.
	 */
	VERSEASSETS_API uLang::CUTF8String FormatFontFaceDesc(const UE::VerseAssets::Fonts::FFontFaceDesc& Face,
		const char* TypeQualifier);

	/**
	 * Formats the MakeFontFamilyAsset call that bakes Desc for the font at AssetPath.
	 * Running the call registers Desc under AssetPath, which is how font matching finds the font's faces.
	 */
	VERSEASSETS_API uLang::CUTF8String FormatMakeFontFamilyAssetCall(const FString& AssetPath,
		const UE::VerseAssets::Fonts::FFontFamilyDesc& Desc);
#endif
}
