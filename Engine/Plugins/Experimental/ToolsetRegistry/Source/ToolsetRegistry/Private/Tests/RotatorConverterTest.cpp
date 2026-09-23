// Copyright Epic Games, Inc. All Rights Reserved.

#include "RotatorConverterTest.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

#include "ScopedSpatialConverterAxisOverride.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/RotatorConverter.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FToolsetRotatorConverterSpec, "AIAssistant.ToolsetRegistry.RotatorConverterSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetRotatorConverterSpec)

void FToolsetRotatorConverterSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;
	using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

	It("Claims every FRotator property, unconditionally", [this]()
	{
		UStruct* Struct = FRotatorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestRotator");

		UE::ToolsetRegistry::FToolsetRotatorConverter Converter;
		TestTrue("Rotator claimed", Converter.CanConvertProperty(Property));
	});

	It("Round-trips an FRotator through JSON in FRU display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);

		FRotatorConverterTest TestIn;
		TestIn.TestRotator = FRotator(10.0, 20.0, 30.0);

		UStruct* Struct = FRotatorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestRotator");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestRotator);
		if (!TestTrue("Json", OutJson.IsValid())) return;

		FRotatorConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.TestRotator));
		TestEqual("Round trip", TestOut.TestRotator, TestIn.TestRotator);
	});

	It("Round-trips an FRotator through JSON in LeftUpForward display mode", [this]()
	{
		// Doesn't assert the exact intermediate LUF left/up/forward values -- that would mean
		// hand-deriving FQuat::ToLUFEuler's matrix decomposition, which is exactly the math this
		// test isn't trying to re-implement. Read(Write(x)) == x still catches the realistic bug:
		// a mismatched tuple order between the converter's to/from-LUF helpers.
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		FRotatorConverterTest TestIn;
		TestIn.TestRotator = FRotator(10.0, 20.0, 30.0);

		UStruct* Struct = FRotatorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestRotator");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestRotator);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (TestTrue("Json object", JsonObject.IsValid()))
		{
			TestTrue("Has left", JsonObject->HasField(TEXT("left")));
			TestTrue("Has up", JsonObject->HasField(TEXT("up")));
			TestTrue("Has forward", JsonObject->HasField(TEXT("forward")));
			TestFalse("No pitch key", JsonObject->HasField(TEXT("pitch")));
		}

		FRotatorConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.TestRotator));
		TestTrue("Round trip", TestOut.TestRotator.Equals(TestIn.TestRotator, UE_KINDA_SMALL_NUMBER));
	});

	It("Accepts raw pitch/yaw/roll input for an FRotator even in LeftUpForward display mode", [this]()
	{
		UStruct* Struct = FRotatorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestRotator");
		const FRotator Original(10.0, 20.0, 30.0);

		TSharedPtr<FJsonValue> RawJson;
		{
			UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);
			RawJson = PropertyToJsonData(Property, &Original);
		}

		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);
		FRotatorConverterTest TestOut;
		TestTrue("Parsed", JsonDataToProperty(RawJson, Property, &TestOut.TestRotator));
		// pitch/yaw/roll is treated as already-FRU: no conversion, unlike left/up/forward input.
		TestTrue("Raw passthrough", TestOut.TestRotator.Equals(Original, UE_KINDA_SMALL_NUMBER));
	});

	It("Accepts left/up/forward input for an FRotator even in FRU display mode", [this]()
	{
		UStruct* Struct = FRotatorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestRotator");
		const FRotator Original(10.0, 20.0, 30.0);

		TSharedPtr<FJsonValue> LUFJson;
		{
			UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
				EAxisList::LeftUpForward);
			LUFJson = PropertyToJsonData(Property, &Original);
		}

		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);
		FRotatorConverterTest TestOut;
		TestTrue("Parsed", JsonDataToProperty(LUFJson, Property, &TestOut.TestRotator));
		// left/up/forward is still converted even while displaying FRU, recovering the original.
		TestTrue("Converted to FRU", TestOut.TestRotator.Equals(Original, UE_KINDA_SMALL_NUMBER));
	});
}

#endif
