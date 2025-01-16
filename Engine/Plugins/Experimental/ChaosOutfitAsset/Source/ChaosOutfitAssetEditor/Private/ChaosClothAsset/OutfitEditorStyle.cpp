// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/OutfitEditorStyle.h"
#include "Misc/LazySingleton.h"
#include "Styling/SlateStyleRegistry.h"

namespace UE::Chaos::ClothAsset
{
	FOutfitEditorStyle::FOutfitEditorStyle()
		: FSlateStyleSet(StyleName)
	{
		FSlateStyleRegistry::RegisterSlateStyle(*this);
	}

	FOutfitEditorStyle::~FOutfitEditorStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}

	FOutfitEditorStyle& FOutfitEditorStyle::Get()
	{
		return TLazySingleton<FOutfitEditorStyle>::Get();
	}

	void FOutfitEditorStyle::TearDown()
	{
		TLazySingleton<FOutfitEditorStyle>::TearDown();
	}
} // namespace UE::Chaos::ClothAsset
