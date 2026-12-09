// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <cstddef>
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantEnum.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using UE::AIAssistant::GetEnumValueFromDescription;
using UE::AIAssistant::GetEnumValueDescription;

#define ADJECTIVE_ENUM(X)         \
	X(EAdjective::Bish, "Whack"), \
	X(EAdjective::Bosh, "Kapow")

enum class EAdjective
{
	Bish = 0,
	Bosh = 1
};

static const EAdjective Adjectives[] = { ADJECTIVE_ENUM(UE_ENUM_VALUE) };

static constexpr uint32 AdjectivesCount =
  UE_ENUM_COUNT(ADJECTIVE_ENUM(UE_ENUM_COUNTER));

static const UE_ENUM_VALUE_DESCRIPTION_TYPE(EAdjective, ADJECTIVE_ENUM)
	AdjectiveDescriptions =
{
	ADJECTIVE_ENUM(UE_ENUM_VALUE_DESCRIPTION)
};

UE_ENUM_METADATA_DECLARE(EAdjective, ADJECTIVE_ENUM);
UE_ENUM_METADATA_DEFINE(EAdjective, ADJECTIVE_ENUM);

BEGIN_DEFINE_SPEC(
	FAIAssistantEnumSpec,
	"AIAssistant.Assistant.Enum",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantEnumSpec)

void FAIAssistantEnumSpec::Define()
{
	It(TEXT("counts the values of an enum"), [this]
	{
		TestEqual(TEXT("EnumCount"), static_cast<int>(AdjectivesCount), 2);
	});

	It(TEXT("lists the values of an enum in declaration order"), [this]
	{
		TestEqual(TEXT("Adjectives[0]"), Adjectives[0], EAdjective::Bish);
		TestEqual(TEXT("Adjectives[1]"), Adjectives[1], EAdjective::Bosh);
	});

	It(TEXT("declares a count, LexToString, and LexFromString through its metadata macro"), [this]
	{
		TestEqual(
			TEXT("AdjectivesCount"),
			EAdjectiveCount,
			AdjectivesCount);
		TestEqual(
			TEXT("Adjective::Bish"),
			LexToString(EAdjective::Bish),
			**GetEnumValueDescription(EAdjectiveDescriptions, EAdjective::Bish));

		EAdjective AdjectiveFromString;
		LexFromString(AdjectiveFromString, TEXT("Kapow"));
		TestEqual(
			TEXT("Adjective::Bosh"),
			AdjectiveFromString,
			EAdjective::Bosh);
	});

	Describe(TEXT("GetEnumValueDescription"), [this]
	{
		It(TEXT("returns the description of each value"), [this]
		{
			TestEqual(
				TEXT("EAdjective::Bish"),
				**GetEnumValueDescription(AdjectiveDescriptions, EAdjective::Bish),
				TEXT("Whack"));
			TestEqual(
				TEXT("EAdjective::Bosh"),
				**GetEnumValueDescription(AdjectiveDescriptions, EAdjective::Bosh),
				TEXT("Kapow"));
		});

		It(TEXT("returns nothing for an out-of-range value"), [this]
		{
			TestFalse(
				TEXT("-1"),
				GetEnumValueDescription(
					AdjectiveDescriptions, static_cast<EAdjective>(-1)).IsSet());
			TestFalse(
				TEXT("99"),
				GetEnumValueDescription(
					AdjectiveDescriptions, static_cast<EAdjective>(99)).IsSet());
		});
	});

	Describe(TEXT("GetEnumValueFromDescription"), [this]
	{
		It(TEXT("returns the value for each description"), [this]
		{
			TestEqual(
				TEXT("EAdjective::Bish"),
				GetEnumValueFromDescription(AdjectiveDescriptions, TEXT("Whack")),
				TOptional<EAdjective>(EAdjective::Bish));
			TestEqual(
				TEXT("EAdjective::Bosh"),
				GetEnumValueFromDescription(AdjectiveDescriptions, TEXT("Kapow")),
				TOptional<EAdjective>(EAdjective::Bosh));
		});

		It(TEXT("returns nothing for an unknown description"), [this]
		{
			TestFalse(
				TEXT("No value"),
				GetEnumValueFromDescription(AdjectiveDescriptions, TEXT("Invalid")).IsSet());
		});

		It(TEXT("matches a description ignoring case when asked"), [this]
		{
			TestEqual(
				TEXT("Adjective::Bish"),
				*GetEnumValueFromDescription(
					AdjectiveDescriptions, TEXT("wHaCk"), ESearchCase::IgnoreCase),
				EAdjective::Bish);
			TestEqual(
				TEXT("Adjective::Bosh"),
				*GetEnumValueFromDescription(
					AdjectiveDescriptions, TEXT("kaPOW"), ESearchCase::IgnoreCase),
				EAdjective::Bosh);
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
