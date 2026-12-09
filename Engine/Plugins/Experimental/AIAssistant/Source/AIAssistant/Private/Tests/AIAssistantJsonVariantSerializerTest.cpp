// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Misc/Variant.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"

#include "AIAssistantEnum.h"
#include "AIAssistantJsonVariantSerializer.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

enum class ESpellType
{
	Shrink,
	Vanish,
};

#define UE_AI_ASSISTANT_SPELL_TYPE_ENUM(X) \
	X(ESpellType::Shrink, "shrink"), \
	X(ESpellType::Vanish, "vanish")

UE_ENUM_METADATA_DECLARE(ESpellType, UE_AI_ASSISTANT_SPELL_TYPE_ENUM);
UE_ENUM_METADATA_DEFINE(ESpellType, UE_AI_ASSISTANT_SPELL_TYPE_ENUM);

struct FShrinkSpell : public FJsonSerializable
{
	FString Size;

	BEGIN_JSON_SERIALIZER
		JSON_SERIALIZE("size", Size);
	END_JSON_SERIALIZER
};

struct FVanishSpell : public FJsonSerializable
{
	int Duration;

	BEGIN_JSON_SERIALIZER
		JSON_SERIALIZE("duration", Duration);
	END_JSON_SERIALIZER
};

struct FSpell : public FJsonSerializable
{
	ESpellType SpellType;
	TVariant<FShrinkSpell, FVanishSpell> Spell;

	BEGIN_JSON_SERIALIZER
		UE_JSON_SERIALIZE_ENUM_VARIANT_BEGIN("spellType", SpellType, "spell", Spell);
			UE_JSON_SERIALIZE_ENUM_VARIANT(ESpellType::Shrink, FShrinkSpell);
			UE_JSON_SERIALIZE_ENUM_VARIANT(ESpellType::Vanish, FVanishSpell);
		UE_JSON_SERIALIZE_ENUM_VARIANT_END();
	END_JSON_SERIALIZER
};

BEGIN_DEFINE_SPEC(
	FAIAssistantJsonVariantSerializerSpec,
	"AIAssistant.Assistant.JsonVariantSerializer",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantJsonVariantSerializerSpec)

void FAIAssistantJsonVariantSerializerSpec::Define()
{
	It(TEXT("saves the variant selected by its enum"), [this]
	{
		FSpell Spell;
		Spell.SpellType = ESpellType::Vanish;
		Spell.Spell.Emplace<FVanishSpell>();
		Spell.Spell.Get<FVanishSpell>().Duration = 42;
		TestEqual(
			TEXT("Spell"),
			Spell.ToJson(false),
			TEXT(R"json({"spellType":"vanish","spell":{"duration":42}})json"));
	});

	It(TEXT("loads the variant selected by its enum"), [this]
	{
		FSpell Spell;
		if (TestTrue(
			TEXT("Spell.FromJson"),
			Spell.FromJson(TEXT(R"json({"spellType":"shrink","spell":{"size":"ant"}})json"))))
		{
			TestEqual(TEXT("Spell.SpellType"), Spell.SpellType, ESpellType::Shrink);
			if (TestTrue(TEXT("Spell.Spell"), Spell.Spell.IsType<FShrinkSpell>()))
			{
				TestEqual(
					TEXT("Spell.Spell.Size"),
					Spell.Spell.Get<FShrinkSpell>().Size,
					TEXT("ant"));
			}
		}
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS