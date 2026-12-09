// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetProcessors/MetaHumanWardrobeItemProcessor.h"

#include "AssetRegistry/AssetData.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace UE::SemanticSearch::Private
{

	UClass &FMetaHumanWardrobeItemProcessor::GetSupportedClass() const
	{
		static UClass *WardrobeItemClass = LoadObject<UClass>(nullptr, TEXT("/Script/MetaHumanCharacterPalette.MetaHumanWardrobeItem"));
		check(WardrobeItemClass);
		return *WardrobeItemClass;
	}

	bool FMetaHumanWardrobeItemProcessor::SupportDerivedClasses() const
	{
		return false;
	}

	TSharedPtr<FJsonObject> FMetaHumanWardrobeItemProcessor::GetMetadata(const TSharedRef<const FAssetData> &InAsset) const
	{
		TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();
		return Metadata;
	}

	FString FMetaHumanWardrobeItemProcessor::GetUserPrompt(const TSharedRef<const FAssetData> &InAsset) const
	{
		return TEXT(
			"Rules:\n"
			"- Ignore color completely.\n"
			"- Focus only on the asset itself.\n"
			"- Do not mention the human model, head, face, pose, lighting, rendering quality, or background.\n"
			"- Use detailed, searchable descriptions with multiple identifying traits.\n"
			"- Describe shape, length, silhouette, structure, layering, styling, fit, and overall design.\n"
			"- Prefer detailed noun phrases over sentences.\n"
			"- Do not use subjective words like \"beautiful\", \"stylish\", or \"realistic\".\n"
			"- Use compact but information-rich descriptions.\n"
			"- Aim for 6–20 words.\n"
			"\n"
			"Groom Assets:\n"
			"- Always mention the groom type:\n"
			"  hair, beard, mustache, eyebrows, eyelashes, peachfuzz\n"
			"- Describe hairstyle, length, shape, or grooming style.\n"
			"- Ignore the human head shown for context.\n"
			"\n"
			"Clothing Assets:\n"
			"- Mention the clothing/body category when relevant:\n"
			"  top, bottom, shoes, jacket, pants, skirt, boots, gloves, etc.\n"
			"- Describe the clothing shape, cut, or style.");
	}

}
