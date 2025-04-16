// Copyright Epic Games, Inc. All Rights Reserved.

#include "Logging/StructuredLogFormat.h"

#if WITH_TESTS

#include "Containers/UnrealString.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Timespan.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE
{

TEST_CASE_NAMED(FStructuredLogFormatTest, "Core::Logging::StructuredLogFormat", "[Core][SmokeFilter]")
{
	const uint8 Binary[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
	const FIoHash ObjectAttachment = FIoHash::HashBuffer(MakeMemoryView(ANSITEXTVIEW("ObjectAttachment")));
	const FIoHash BinaryAttachment = FIoHash::HashBuffer(MakeMemoryView(ANSITEXTVIEW("BinaryAttachment")));
	const FIoHash Hash = FIoHash::HashBuffer(MakeMemoryView(ANSITEXTVIEW("Hash")));
	const FGuid Uuid = FGuid::NewGuidFromHash(FBlake3::HashBuffer(MakeMemoryView(ANSITEXTVIEW("Guid"))));
	const FDateTime DateTime(2025, 4, 10, 11, 15, 30, 123);
	const FTimespan TimeSpan(10, 11, 15, 30, 123456789);
	const FCbObjectId ObjectId = FromGuid(FGuid::NewGuidFromHash(FBlake3::HashBuffer(MakeMemoryView(ANSITEXTVIEW("ObjectId")))));
	const uint8 CustomById[8] = { 17, 18, 19, 20, 21, 22, 23, 24 };
	const uint8 CustomByName[4] = { 25, 26, 27, 28 };

	const auto MakeFields = [&]
	{
		TCbWriter<1024> Fields;

		Fields.BeginObject(ANSITEXTVIEW("Object"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.EndObject();

		Fields.BeginArray(ANSITEXTVIEW("Array"));
		Fields.AddInteger(1);
		Fields.AddInteger(2);
		Fields.AddInteger(3);
		Fields.EndArray();

		Fields.AddNull(ANSITEXTVIEW("Null"));
		Fields.AddBinary(ANSITEXTVIEW("Binary"), MakeMemoryView(Binary));
		Fields.AddString(ANSITEXTVIEW("String"), ANSITEXTVIEW("\"Quote\" with 4 words."));
		Fields.AddInteger(ANSITEXTVIEW("IntegerNegative"), -64);
		Fields.AddInteger(ANSITEXTVIEW("IntegerPositive"), 63);
		Fields.AddFloat(ANSITEXTVIEW("Float"), 128.25f);
		Fields.AddFloat(ANSITEXTVIEW("Double"), 123.456);
		Fields.AddBool(ANSITEXTVIEW("False"), false);
		Fields.AddBool(ANSITEXTVIEW("True"), true);
		Fields.AddObjectAttachment(ANSITEXTVIEW("ObjectAttachment"), ObjectAttachment);
		Fields.AddBinaryAttachment(ANSITEXTVIEW("BinaryAttachment"), BinaryAttachment);
		Fields.AddHash(ANSITEXTVIEW("Hash"), Hash);
		Fields.AddUuid(ANSITEXTVIEW("Uuid"), Uuid);
		Fields.AddDateTime(ANSITEXTVIEW("DateTime"), DateTime);
		Fields.AddTimeSpan(ANSITEXTVIEW("TimeSpan"), TimeSpan);
		Fields.AddObjectId(ANSITEXTVIEW("ObjectId"), ObjectId);
		Fields.AddCustom(ANSITEXTVIEW("CustomById"), 128, MakeMemoryView(CustomById));
		Fields.AddCustom(ANSITEXTVIEW("CustomByName"), ANSITEXTVIEW("Custom"), MakeMemoryView(CustomByName));

		Fields.BeginObject(ANSITEXTVIEW("ObjectText"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("X=1;Y=2;Z=3"));
		Fields.EndObject();

		Fields.BeginObject(ANSITEXTVIEW("ObjectWithNestedText"));
		Fields.BeginObject(ANSITEXTVIEW("X"));
		Fields.AddInteger(ANSITEXTVIEW("$value"), 1);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0001"));
		Fields.EndObject();
		Fields.BeginObject(ANSITEXTVIEW("Y"));
		Fields.AddInteger(ANSITEXTVIEW("$value"), 2);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0002"));
		Fields.EndObject();
		Fields.BeginObject(ANSITEXTVIEW("Z"));
		Fields.AddInteger(ANSITEXTVIEW("$value"), 3);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0003"));
		Fields.EndObject();
		Fields.EndObject();

		Fields.BeginArray(ANSITEXTVIEW("ArrayWithNestedText"));
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("$value"), 1);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0001"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("$value"), 2);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0002"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("$value"), 3);
		Fields.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("0003"));
		Fields.EndObject();
		Fields.EndArray();

		return Fields.Save();
	};

	const FCbFieldIterator Fields = MakeFields();

	const auto Test = [&Fields](const TCHAR* Format, FUtf8StringView Expected, const FLogTemplateOptions& Options = {})
	{
		FLogTemplate* Template = CreateLogTemplate(Format, Options);
		TUtf8StringBuilder<1024> Message;
		FormatLogTo(Message, Template, Fields);
		DestroyLogTemplate(Template);
		// TODO: Requires a fix for CaptureExpressionsAndValues in LowLevelTestAdapter.h
		//CAPTURE(Format, Expected, Message);
		CHECK(Message.ToView().Equals(Expected));
	};

	// Test each of the types that can be represented by compact binary.
	Test(TEXT("{Object}"), UTF8TEXTVIEW(R"({"X": 1, "Y": 2, "Z": 3})"));
	Test(TEXT("{Array}"), UTF8TEXTVIEW(R"([1, 2, 3])"));
	Test(TEXT("{Null}"), UTF8TEXTVIEW(R"(null)"));
	Test(TEXT("{Binary}"), UTF8TEXTVIEW(R"("AQIDBAUGBwgJCgsMDQ4PEA==")"));
	Test(TEXT("{String}"), UTF8TEXTVIEW(R"("Quote" with 4 words.)"));
	Test(TEXT("{IntegerNegative}"), UTF8TEXTVIEW(R"(-64)"));
	Test(TEXT("{IntegerPositive}"), UTF8TEXTVIEW(R"(63)"));
	Test(TEXT("{Float}"), UTF8TEXTVIEW(R"(128.25)"));
	Test(TEXT("{Double}"), UTF8TEXTVIEW(R"(123.456)"));
	Test(TEXT("{False}"), UTF8TEXTVIEW(R"(false)"));
	Test(TEXT("{True}"), UTF8TEXTVIEW(R"(true)"));
	Test(TEXT("{ObjectAttachment}"), UTF8TEXTVIEW(R"(cb42395cfe025324d80c31c88746d3392f330e58)"));
	Test(TEXT("{BinaryAttachment}"), UTF8TEXTVIEW(R"(0ba7b01905a760046bacb86f092f291924c1f24a)"));
	Test(TEXT("{Hash}"), UTF8TEXTVIEW(R"(700b0783bebf169c6d473141e82dd88c67f31ce2)"));
	Test(TEXT("{Uuid}"), UTF8TEXTVIEW(R"(b1718295-2b3d-3379-9948-ef46ee9de6c3)"));
	Test(TEXT("{DateTime}"), UTF8TEXTVIEW(R"(2025-04-10T11:15:30.123Z)"));
	Test(TEXT("{TimeSpan}"), UTF8TEXTVIEW(R"(+10.11:15:30.123456700)"));
	Test(TEXT("{ObjectId}"), UTF8TEXTVIEW(R"(354fa969c46eb24d1ea03026)"));
	Test(TEXT("{CustomById}"), UTF8TEXTVIEW(R"({"Id":128,"Data":"ERITFBUWFxg="})"));
	Test(TEXT("{CustomByName}"), UTF8TEXTVIEW(R"({"Name":"Custom","Data":"GRobHA=="})"));

	// Test an object with a $text field.
	Test(TEXT("{ObjectText}"), UTF8TEXTVIEW(R"(X=1;Y=2;Z=3)"));

	// Test an object and an array with nested $text fields.
	Test(TEXT("{ObjectWithNestedText}"), UTF8TEXTVIEW(R"({"X": 0001, "Y": 0002, "Z": 0003})"));
	Test(TEXT("{ArrayWithNestedText}"), UTF8TEXTVIEW(R"([0001, 0002, 0003])"));

	// Test accessing sub-object fields.
	Test(TEXT("{{{Object/X}, {Object/Y}, {Object/Z}}}"), UTF8TEXTVIEW("{1, 2, 3}"), {.bAllowSubObjectReferences = true});
	Test(TEXT("{ObjectText/X}"), UTF8TEXTVIEW("1"), {.bAllowSubObjectReferences = true});
	Test(TEXT("{ObjectWithNestedText/X}"), UTF8TEXTVIEW("0001"), {.bAllowSubObjectReferences = true});
}

} // UE

#endif // WITH_TESTS
