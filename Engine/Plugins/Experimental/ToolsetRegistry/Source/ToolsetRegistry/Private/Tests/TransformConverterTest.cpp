// Copyright Epic Games, Inc. All Rights Reserved.

#include "TransformConverterTest.h"

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

#include "ScopedSpatialConverterAxisOverride.h"
#include "ToolsetRegistry/ToolsetJson.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FToolsetTransformConverterSpec, "AIAssistant.ToolsetRegistry.TransformConverterSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void TestTransformSchema(const TSharedPtr<FJsonObject>& Schema);
END_DEFINE_SPEC(FToolsetTransformConverterSpec)

void FToolsetTransformConverterSpec::TestTransformSchema(const TSharedPtr<FJsonObject>& Schema)
{
	if (!TestTrue("Schema", Schema.IsValid())) return;

	FString Type;
	TestTrue("Type", Schema->TryGetStringField(TEXT("type"), Type));
	TestEqual("Type", Type, FString(TEXT("object")));

	TestFalse("No required", Schema->HasField(TEXT("required")));

	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!(TestTrue("Properties", Schema->TryGetObjectField(TEXT("properties"), Properties)) &&
		Properties))
	{
		return;
	}
	for (const FString& Field : TArray<FString>{ TEXT("location"), TEXT("rotation"), TEXT("scale") })
	{
		const TSharedPtr<FJsonObject>* SubSchema = nullptr;
		TestTrue(*Field, Properties->Get()->TryGetObjectField(Field, SubSchema));
	}
}

void FToolsetTransformConverterSpec::Define()
{
	using namespace UE::ToolsetRegistry::Internal;
	using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

	It("Converts FTransform property to transform schema", [this]()
	{
		UStruct* Struct = FTransformConverterTest::StaticStruct();
		FProperty* Prop = Struct->FindPropertyByName("TestTransform");
		const TSharedPtr<FJsonObject> Schema = PropertyToJsonSchema(Prop);
		TestTransformSchema(Schema);
	});

	It("Round-trips an FTransform through JSON in FRU display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);

		FTransformConverterTest TestIn;
		TestIn.TestTransform = FTransform(
			FRotator(10.f, 20.f, 30.f).Quaternion(),
			FVector(100.f, 200.f, 300.f),
			FVector(2.f, 3.f, 4.f));

		UStruct* Struct = FTransformConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestTransform");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestTransform);
		if (!TestTrue("Json", OutJson.IsValid())) return;

		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		TestTrue("location", JsonObject->HasField(TEXT("location")));
		TestTrue("rotation", JsonObject->HasField(TEXT("rotation")));
		TestTrue("scale", JsonObject->HasField(TEXT("scale")));

		FTransformConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.TestTransform));
		TestEqual("Location", TestOut.TestTransform.GetTranslation(),
			TestIn.TestTransform.GetTranslation());
		TestEqual("Rotation", TestOut.TestTransform.GetRotation().Rotator(),
			TestIn.TestTransform.GetRotation().Rotator());
		TestEqual("Scale", TestOut.TestTransform.GetScale3D(),
			TestIn.TestTransform.GetScale3D());
	});

	It("Round-trips an FTransform through JSON in LeftUpForward display mode", [this]()
	{
		// Checks Scale's JSON value directly, not just that it round-trips: a passthrough bug could
		// otherwise still accidentally round-trip this symmetric input.
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		FTransformConverterTest TestIn;
		TestIn.TestTransform = FTransform(
			FRotator(10.f, 20.f, 30.f).Quaternion(),
			FVector(100.f, 200.f, 300.f),
			FVector(2.f, 3.f, 4.f));

		UStruct* Struct = FTransformConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestTransform");

		TSharedPtr<FJsonValue> OutJson = PropertyToJsonData(Property, &TestIn.TestTransform);
		if (!TestTrue("Json", OutJson.IsValid())) return;
		TSharedPtr<FJsonObject> JsonObject = OutJson->AsObject();
		if (!TestTrue("Json object", JsonObject.IsValid())) return;

		const TSharedPtr<FJsonObject>* ScaleJson = nullptr;
		if (TestTrue("scale", JsonObject->TryGetObjectField(TEXT("scale"), ScaleJson)) && ScaleJson)
		{
			// Scale's fields relabel the same as Location's (left/up/forward), but the values are
			// never negated: Left is Y unchanged, not -Y.
			double Left = 0.0, Up = 0.0, Forward = 0.0;
			(*ScaleJson)->TryGetNumberField(TEXT("left"), Left);
			(*ScaleJson)->TryGetNumberField(TEXT("up"), Up);
			(*ScaleJson)->TryGetNumberField(TEXT("forward"), Forward);
			TestFalse("scale has no x", (*ScaleJson)->HasField(TEXT("x")));
			TestEqual("Scale left (Y) not negated", Left, 3.0);
			TestEqual("Scale up (Z)", Up, 4.0);
			TestEqual("Scale forward (X)", Forward, 2.0);
		}

		const TSharedPtr<FJsonObject>* LocationJson = nullptr;
		if (TestTrue("location", JsonObject->TryGetObjectField(TEXT("location"), LocationJson)) && LocationJson)
		{
			TestTrue("location.left", (*LocationJson)->HasField(TEXT("left")));
			TestFalse("location has no x", (*LocationJson)->HasField(TEXT("x")));
		}
		const TSharedPtr<FJsonObject>* RotationJson = nullptr;
		if (TestTrue("rotation", JsonObject->TryGetObjectField(TEXT("rotation"), RotationJson)) && RotationJson)
		{
			TestTrue("rotation.left", (*RotationJson)->HasField(TEXT("left")));
			TestFalse("rotation has no pitch", (*RotationJson)->HasField(TEXT("pitch")));
		}

		FTransformConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(OutJson, Property, &TestOut.TestTransform));
		TestTrue("Location round trip", TestOut.TestTransform.GetTranslation().Equals(
			TestIn.TestTransform.GetTranslation(), UE_KINDA_SMALL_NUMBER));
		TestTrue("Rotation round trip", TestOut.TestTransform.GetRotation().Rotator().Equals(
			TestIn.TestTransform.GetRotation().Rotator(), UE_KINDA_SMALL_NUMBER));
		TestEqual("Scale round trip", TestOut.TestTransform.GetScale3D(),
			TestIn.TestTransform.GetScale3D());
	});

	It("Partial FTransform JSON preserves unset fields", [this]()
	{
		// Verify JsonDataToProperty with a partial JSON object (only location) leaves
		// the existing rotation and scale unchanged — matching to_ue semantics.
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(EAxisList::XYZ);

		const FRotator OriginalRotation(45.f, 90.f, 0.f);
		const FVector OriginalScale(2.f, 2.f, 2.f);

		FTransformConverterTest Test;
		Test.TestTransform = FTransform(
			OriginalRotation.Quaternion(), FVector::ZeroVector, OriginalScale);

		UStruct* Struct = FTransformConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestTransform");

		const FVector NewLocation(1.f, 2.f, 3.f);
		TSharedPtr<FJsonObject> LocationJson = MakeShared<FJsonObject>();
		LocationJson->SetNumberField(TEXT("x"), NewLocation.X);
		LocationJson->SetNumberField(TEXT("y"), NewLocation.Y);
		LocationJson->SetNumberField(TEXT("z"), NewLocation.Z);

		TSharedPtr<FJsonObject> PartialJson = MakeShared<FJsonObject>();
		PartialJson->SetObjectField(TEXT("location"), LocationJson);

		TestTrue("Output", JsonDataToProperty(
			MakeShared<FJsonValueObject>(PartialJson), Property, &Test.TestTransform));
		TestEqual("Location updated", Test.TestTransform.GetTranslation(), NewLocation);
		TestEqual("Rotation preserved", Test.TestTransform.GetRotation().Rotator(), OriginalRotation);
		TestEqual("Scale preserved", Test.TestTransform.GetScale3D(), OriginalScale);
	});

	It("Accepts x/y/z location input for an FTransform even in LeftUpForward display mode", [this]()
	{
		UE::ToolsetRegistry::Tests::FScopedSpatialConverterAxisOverride Override(
			EAxisList::LeftUpForward);

		TSharedPtr<FJsonObject> LocationJson = MakeShared<FJsonObject>();
		LocationJson->SetNumberField(TEXT("x"), 1.0);
		LocationJson->SetNumberField(TEXT("y"), 2.0);
		LocationJson->SetNumberField(TEXT("z"), 3.0);
		TSharedPtr<FJsonObject> TransformJson = MakeShared<FJsonObject>();
		TransformJson->SetObjectField(TEXT("location"), LocationJson);

		UStruct* Struct = FTransformConverterTest::StaticStruct();
		FProperty* Property = Struct->FindPropertyByName("TestTransform");

		FTransformConverterTest TestOut;
		TestTrue("Output", JsonDataToProperty(
			MakeShared<FJsonValueObject>(TransformJson), Property, &TestOut.TestTransform));
		// x/y/z is treated as already-FRU even while displaying LUF.
		TestEqual("Location raw passthrough", TestOut.TestTransform.GetTranslation(), FVector(1.0, 2.0, 3.0));
	});
}

#endif
