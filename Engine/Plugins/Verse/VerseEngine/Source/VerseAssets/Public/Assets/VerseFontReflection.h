// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISolarisModule.h"

namespace verse::FontReflection
{
#if WITH_VERSE_COMPILER
	/**
	 * Reflects each UFont as a font_family value, for projects with internal API access only.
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
#endif
}
