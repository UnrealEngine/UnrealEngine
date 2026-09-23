// Copyright Epic Games, Inc. All Rights Reserved.

#include "VectorConverterTest.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

#include "ScopedSpatialConverterAxisOverride.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/VectorConverter.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FToolsetVectorConverterSpec, "AIAssistant.ToolsetRegistry.VectorConverterSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolsetVectorConverterSpec)

void FToolsetVectorConverterSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;
	using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

	It("Claims a meta=(Spatial) FVector property", [this]()
	{
		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialVector");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;
		TestTrue("Spatial vector claimed", Converter.CanConvertProperty(Property));
	});

	It("Claims a meta=(SpatialScale) FVector property", [this]()
	{
		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialScaleVector");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;
		TestTrue("Spatial scale vector claimed", Converter.CanConvertProperty(Property));
	});

	It("Does not claim a plain (untagged) FVector property", [this]()
	{
		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("PlainVector");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;
		TestFalse("Plain vector not claimed", Converter.CanConvertProperty(Property));
	});

	It("Claims an untagged FVector UFunction parameter", [this]()
	{
		UFunction* Function = UVectorConverterFunctionTest::StaticClass()->FindFunctionByName(
			"FunctionWithVectorParamAndReturn");
		FProperty* Property = Function->FindPropertyByName("Position");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;
		TestTrue("UFunction param claimed", Converter.CanConvertProperty(Property));
	});

	It("Preserves an untagged FVector UFunction parameter's own description in its schema", [this]()
	{
		UFunction* Function = UVectorConverterFunctionTest::StaticClass()->FindFunctionByName(
			"FunctionWithVectorParamAndReturn");
		FProperty* Property = Function->FindPropertyByName("Position");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;

		{
			UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);
			TSharedPtr<FJsonObject> Schema = Converter.PropertyToJsonSchema(Property);
			FString Description;
			TestTrue("FRU description present", Schema.IsValid() &&
				Schema->TryGetStringField(TEXT("description"), Description));
			TestEqual("FRU description", Description, FString(TEXT("World-space destination for testing.")));
		}
		{
			UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
				EAxisList::LeftUpForward);
			TSharedPtr<FJsonObject> Schema = Converter.PropertyToJsonSchema(Property);
			FString Description;
			TestTrue("LUF description present", Schema.IsValid() &&
				Schema->TryGetStringField(TEXT("description"), Description));
			TestEqual("LUF description", Description, FString(TEXT("World-space destination for testing.")));
		}
	});

	It("Claims an untagged FVector UFunction return value", [this]()
	{
		UFunction* Function = UVectorConverterFunctionTest::StaticClass()->FindFunctionByName(
			"FunctionWithVectorParamAndReturn");
		FProperty* Property = Function->FindPropertyByName("ReturnValue");

		UE::ToolsetRegistry::FToolsetVectorConverter Converter;
		TestTrue("UFunction return value claimed", Converter.CanConvertProperty(Property));
	});

	It("Round-trips a meta=(Spatial) FVector through JSON in FRU display mode (passthrough)", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);

		FVectorConverterTest TestIn;
		TestIn.SpatialVector = FVector(1.0, 2.0, 3.0);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialVector");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.SpatialVector);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		double X = 0.0, Y = 0.0, Z = 0.0;
		JsonObject->TryGetNumberField(TEXT("x"), X);
		JsonObject->TryGetNumberField(TEXT("y"), Y);
		JsonObject->TryGetNumberField(TEXT("z"), Z);
		TestEqual("X unchanged", X, 1.0);
		TestEqual("Y unchanged", Y, 2.0);
		TestEqual("Z unchanged", Z, 3.0);

		FVectorConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.SpatialVector));
		TestEqual("Round trip", TestOut.SpatialVector, TestIn.SpatialVector);
	});

	It("Exports left/up/forward for a meta=(Spatial) FVector in LeftUpForward display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		FVectorConverterTest TestIn;
		TestIn.SpatialVector = FVector(1.0, 2.0, 3.0);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialVector");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.SpatialVector);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		// X (Forward) and Z (Up) map straight across; Y (Right in engine terms) is negated to Left.
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		TestTrue("Has left", JsonObject->TryGetNumberField(TEXT("left"), Left));
		TestTrue("Has up", JsonObject->TryGetNumberField(TEXT("up"), Up));
		TestTrue("Has forward", JsonObject->TryGetNumberField(TEXT("forward"), Forward));
		TestFalse("No x key", JsonObject->HasField(TEXT("x")));
		TestEqual("Left", Left, -2.0);
		TestEqual("Up", Up, 3.0);
		TestEqual("Forward", Forward, 1.0);

		FVectorConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.SpatialVector));
		TestEqual("Round trip", TestOut.SpatialVector, TestIn.SpatialVector);
	});

	It("Accepts raw x/y/z input for a meta=(Spatial) FVector even in LeftUpForward display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetNumberField(TEXT("x"), 1.0);
		JsonObject->SetNumberField(TEXT("y"), 2.0);
		JsonObject->SetNumberField(TEXT("z"), 3.0);
		TSharedPtr<FJsonValue> InJson = MakeShared<FJsonValueObject>(JsonObject);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialVector");

		FVectorConverterTest TestOut;
		TestTrue("Parsed", JsonDataToProperty(InJson, Property, &TestOut.SpatialVector));
		// x/y/z is treated as already-FRU: no conversion, unlike left/up/forward input.
		TestEqual("Raw passthrough", TestOut.SpatialVector, FVector(1.0, 2.0, 3.0));
	});

	It("Accepts left/up/forward input for a meta=(Spatial) FVector even in FRU display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);

		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetNumberField(TEXT("left"), 2.0);
		JsonObject->SetNumberField(TEXT("up"), 3.0);
		JsonObject->SetNumberField(TEXT("forward"), 1.0);
		TSharedPtr<FJsonValue> InJson = MakeShared<FJsonValueObject>(JsonObject);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialVector");

		FVectorConverterTest TestOut;
		TestTrue("Parsed", JsonDataToProperty(InJson, Property, &TestOut.SpatialVector));
		TestEqual("Converted to FRU", TestOut.SpatialVector, FVector(1.0, -2.0, 3.0));
	});

	It("Relabels but does not negate a meta=(SpatialScale) FVector in LeftUpForward display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		FVectorConverterTest TestIn;
		TestIn.SpatialScaleVector = FVector(1.0, 2.0, 3.0);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("SpatialScaleVector");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.SpatialScaleVector);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		double Left = 0.0, Up = 0.0, Forward = 0.0;
		TestTrue("Has left", JsonObject->TryGetNumberField(TEXT("left"), Left));
		TestTrue("Has up", JsonObject->TryGetNumberField(TEXT("up"), Up));
		TestTrue("Has forward", JsonObject->TryGetNumberField(TEXT("forward"), Forward));
		TestEqual("Left (Y) not negated", Left, 2.0);
		TestEqual("Up", Up, 3.0);
		TestEqual("Forward", Forward, 1.0);

		FVectorConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.SpatialScaleVector));
		TestEqual("Round trip", TestOut.SpatialScaleVector, TestIn.SpatialScaleVector);
	});

	It("Does not negate an untagged (non-Spatial) FVector even in LeftUpForward display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		FVectorConverterTest TestIn;
		TestIn.PlainVector = FVector(1.0, 2.0, 3.0);

		UStruct* Struct = FVectorConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("PlainVector");

		// No registered converter claims this property, so it goes through the default
		// reflection-based pipeline untouched regardless of display mode.
		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.PlainVector);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		double Y = 0.0;
		JsonObject->TryGetNumberField(TEXT("y"), Y);
		TestEqual("Y unchanged", Y, 2.0);
	});
}

#endif
