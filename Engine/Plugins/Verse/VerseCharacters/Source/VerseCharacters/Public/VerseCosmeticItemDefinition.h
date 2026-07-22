// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "Characters.verse_cosmetic_item_definition.gen.h"
#include "Characters.verse_cosmetic_variant_token_item_definition.gen.h"

namespace verse
{
	class verse_cosmetic_item_definition : public UObject
	{
		VERSE_COSMETIC_ITEM_DEFINITION_DEF()

	public:

		TVal<verse::string> TemplateID;

		TVal<verse::string> PrimaryAssetId;
	};

	class verse_cosmetic_variant_token_item_definition : public verse_cosmetic_item_definition
	{
		VERSE_COSMETIC_VARIANT_TOKEN_ITEM_DEFINITION_DEF()

	public:

		TVal<TOptional<TNonNullPtr<verse::verse_cosmetic_item_definition>>> ItemDefinition;
	};
}