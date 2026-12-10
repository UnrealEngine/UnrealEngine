// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/StructuredLogFormat.h"

#if WITH_TESTS

#include "Containers/UnrealString.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Logging/StructuredLog.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Timespan.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Tests/TestHarnessAdapter.h"

#define LOCTEXT_NAMESPACE "StructuredLogFormatTest"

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
		Fields.AddInteger(ANSITEXTVIEW("Large"), 1234567);
		Fields.AddFloat(ANSITEXTVIEW("LargeDouble"), 1234567.5);
		Fields.AddBool(ANSITEXTVIEW("False"), false);
		Fields.AddBool(ANSITEXTVIEW("True"), true);
		Fields.AddInteger(ANSITEXTVIEW("Width"), 30);
		Fields.AddInteger(ANSITEXTVIEW("Prec"), 2);
		Fields.AddObjectAttachment(ANSITEXTVIEW("ObjectAttachment"), ObjectAttachment);
		Fields.AddBinaryAttachment(ANSITEXTVIEW("BinaryAttachment"), BinaryAttachment);
		Fields.AddHash(ANSITEXTVIEW("Hash"), Hash);
		Fields.AddUuid(ANSITEXTVIEW("Uuid"), Uuid);
		Fields.AddDateTime(ANSITEXTVIEW("DateTime"), DateTime);
		Fields.AddTimeSpan(ANSITEXTVIEW("TimeSpan"), TimeSpan);
		Fields.AddObjectId(ANSITEXTVIEW("ObjectId"), ObjectId);
		Fields.AddCustom(ANSITEXTVIEW("CustomById"), 128, MakeMemoryView(CustomById));
		Fields.AddCustom(ANSITEXTVIEW("CustomByName"), ANSITEXTVIEW("Custom"), MakeMemoryView(CustomByName));

		Fields.BeginObject(ANSITEXTVIEW("ObjectWithStrings"));
		Fields.AddString(ANSITEXTVIEW("A"), ANSITEXTVIEW("One"));
		Fields.AddString(ANSITEXTVIEW("B"), ANSITEXTVIEW("Two, Three"));
		Fields.AddString(ANSITEXTVIEW("C"), ANSITEXTVIEW("\"Quote\" and \\Slash\\ and \tTab"));
		Fields.AddInteger(ANSITEXTVIEW("D"), 4);
		Fields.EndObject();

		Fields.BeginArray(ANSITEXTVIEW("ArrayWithStrings"));
		Fields.AddString(ANSITEXTVIEW("One"));
		Fields.AddString(ANSITEXTVIEW("Two, Three"));
		Fields.AddString(ANSITEXTVIEW("\"Quote\""));
		Fields.EndArray();

		Fields.BeginArray(ANSITEXTVIEW("ArrayWithNestedStrings"));
		Fields.BeginObject();
		Fields.AddString(ANSITEXTVIEW("Name"), ANSITEXTVIEW("Inner"));
		Fields.EndObject();
		Fields.BeginArray();
		Fields.AddString(ANSITEXTVIEW("Deep"));
		Fields.EndArray();
		Fields.EndArray();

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

		Fields.BeginObject(ANSITEXTVIEW("ObjectFormat"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("X={X};Y={Y};Z={Z}"));
		Fields.EndObject();

		Fields.BeginObject(ANSITEXTVIEW("ObjectWithNestedFormat"));
		Fields.BeginObject(ANSITEXTVIEW("Point"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("X={X};Y={Y};Z={Z}"));
		Fields.EndObject();
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("Target=({Point}); X={Point/X}"));
		Fields.EndObject();

		Fields.BeginArray(ANSITEXTVIEW("ArrayWithNestedFormat"));
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("X={X}"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("Y={Y}"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("Z={Z}"));
		Fields.EndObject();
		Fields.EndArray();

		Fields.BeginObject(ANSITEXTVIEW("ObjectLocFormat"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		SerializeLogFormat(Fields, LOCTEXT("ObjectLocFormat", "X={X};Y={Y};Z={Z}"));
		Fields.EndObject();

		Fields.BeginObject(ANSITEXTVIEW("ObjectWithNestedLocFormat"));
		Fields.BeginObject(ANSITEXTVIEW("Point"));
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		SerializeLogFormat(Fields, LOCTEXT("ObjectWithNestedLocFormatPoint", "X={X};Y={Y};Z={Z}"));
		Fields.EndObject();
		SerializeLogFormat(Fields, LOCTEXT("ObjectWithNestedLocFormat", "Target=({Point}); X={Point/X}"));
		Fields.EndObject();

		Fields.BeginArray(ANSITEXTVIEW("ArrayWithNestedLocFormat"));
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("X"), 1);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("X={X}"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("Y"), 2);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("Y={Y}"));
		Fields.EndObject();
		Fields.BeginObject();
		Fields.AddInteger(ANSITEXTVIEW("Z"), 3);
		Fields.AddString(ANSITEXTVIEW("$format"), ANSITEXTVIEW("Z={Z}"));
		Fields.EndObject();
		Fields.EndArray();

		return Fields.Save();
	};

	const FCbFieldIterator Fields = MakeFields();

	// Localized formats pass numeric fields to FText::Format, which formats them for the current culture, so
	// expected messages containing localized numbers are built with FText rather than written as invariant text.
	const auto FromText = [](const FText& Text)
	{
		return TUtf8StringBuilder<64>(InPlace, *Text.ToString());
	};
	const FText LocPointText = FText::Format(INVTEXT("X={0};Y={1};Z={2}"), 1, 2, 3);
	const FText LocNestedPointText = FText::Format(INVTEXT("Target=({0}); X={1}"), LocPointText, 1);

	const auto Test = [&Fields](const UTF8CHAR* Format, FUtf8StringView Expected, const FLogTemplateOptions& Options = {})
	{
		FInlineLogTemplate Template(Format, Options);
		TUtf8StringBuilder<1024> Message;
		Template.FormatTo(Message, Fields);
		// TODO: Requires a fix for CaptureExpressionsAndValues in LowLevelTestAdapter.h
		//CAPTURE(Format, Expected, Message);
		CHECK(Message.ToView().Equals(Expected));
	};

	// Invalid
	//Test(UTF8TEXT("Text } Text"), ANSITEXTVIEW(""));
	//Test(UTF8TEXT("Text { Text"), ANSITEXTVIEW(""));
	//Test(UTF8TEXT("{Missing}"), ANSITEXTVIEW(""));

	// Test each of the types that can be represented by compact binary.
	Test(UTF8TEXT("{Object}"), ANSITEXTVIEW(R"({"X": 1, "Y": 2, "Z": 3})"));
	Test(UTF8TEXT("{Array}"), ANSITEXTVIEW(R"([1, 2, 3])"));
	Test(UTF8TEXT("{Null}"), ANSITEXTVIEW(R"(null)"));
	Test(UTF8TEXT("{Binary}"), ANSITEXTVIEW(R"("AQIDBAUGBwgJCgsMDQ4PEA==")"));
	Test(UTF8TEXT("{String}"), ANSITEXTVIEW(R"("Quote" with 4 words.)"));
	Test(UTF8TEXT("{IntegerNegative}"), ANSITEXTVIEW(R"(-64)"));
	Test(UTF8TEXT("{IntegerPositive}"), ANSITEXTVIEW(R"(63)"));
	Test(UTF8TEXT("{Float}"), ANSITEXTVIEW(R"(128.25)"));
	Test(UTF8TEXT("{Double}"), ANSITEXTVIEW(R"(123.456)"));
	Test(UTF8TEXT("{False}"), ANSITEXTVIEW(R"(false)"));
	Test(UTF8TEXT("{True}"), ANSITEXTVIEW(R"(true)"));
	Test(UTF8TEXT("{ObjectAttachment}"), ANSITEXTVIEW(R"(cb42395cfe025324d80c31c88746d3392f330e58)"));
	Test(UTF8TEXT("{BinaryAttachment}"), ANSITEXTVIEW(R"(0ba7b01905a760046bacb86f092f291924c1f24a)"));
	Test(UTF8TEXT("{Hash}"), ANSITEXTVIEW(R"(700b0783bebf169c6d473141e82dd88c67f31ce2)"));
	Test(UTF8TEXT("{Uuid}"), ANSITEXTVIEW(R"(b1718295-2b3d-3379-9948-ef46ee9de6c3)"));
	Test(UTF8TEXT("{DateTime}"), ANSITEXTVIEW(R"(2025-04-10T11:15:30.123Z)"));
	Test(UTF8TEXT("{TimeSpan}"), ANSITEXTVIEW(R"(+10.11:15:30.123456700)"));
	Test(UTF8TEXT("{ObjectId}"), ANSITEXTVIEW(R"(354fa969c46eb24d1ea03026)"));
	Test(UTF8TEXT("{CustomById}"), ANSITEXTVIEW(R"({"Id":128,"Data":"ERITFBUWFxg="})"));
	Test(UTF8TEXT("{CustomByName}"), ANSITEXTVIEW(R"({"Name":"Custom","Data":"GRobHA=="})"));

	// A string nested in the JSON fallback for an object or an array is quoted and escaped, unlike a
	// string formatted as a top-level field value, where it is written verbatim.
	Test(UTF8TEXT("{ObjectWithStrings}"), ANSITEXTVIEW(R"({"A": "One", "B": "Two, Three", "C": "\"Quote\" and \\Slash\\ and \tTab", "D": 4})"));
	Test(UTF8TEXT("{ArrayWithStrings}"), ANSITEXTVIEW(R"(["One", "Two, Three", "\"Quote\""])"));
	Test(UTF8TEXT("{ArrayWithNestedStrings}"), ANSITEXTVIEW(R"([{"Name": "Inner"}, ["Deep"]])"));
	Test(UTF8TEXT("{ObjectWithStrings/A}"), ANSITEXTVIEW(R"(One)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithStrings[1]}"), ANSITEXTVIEW(R"(Two, Three)"), {.bAllowSubObjectReferences = true});

	// Test an object with a $text field.
	Test(UTF8TEXT("{ObjectText}"), ANSITEXTVIEW(R"(X=1;Y=2;Z=3)"));

	// Test an object and an array with nested $text fields.
	Test(UTF8TEXT("{ObjectWithNestedText}"), ANSITEXTVIEW(R"({"X": 0001, "Y": 0002, "Z": 0003})"));
	Test(UTF8TEXT("{ArrayWithNestedText}"), ANSITEXTVIEW(R"([0001, 0002, 0003])"));

	// Test $format fields.
	Test(UTF8TEXT("{ObjectFormat}"), ANSITEXTVIEW(R"(X=1;Y=2;Z=3)"));
	Test(UTF8TEXT("{ObjectWithNestedFormat}"), ANSITEXTVIEW(R"(Target=(X=1;Y=2;Z=3); X=1)"));
	Test(UTF8TEXT("{ArrayWithNestedFormat}"), ANSITEXTVIEW(R"([X=1, Y=2, Z=3])"));

	// Test $locformat fields.
	Test(UTF8TEXT("{ObjectLocFormat}"), FromText(LocPointText));
	Test(UTF8TEXT("{ObjectWithNestedLocFormat}"), FromText(LocNestedPointText));
	Test(UTF8TEXT("{ArrayWithNestedLocFormat}"), ANSITEXTVIEW(R"([X=1, Y=2, Z=3])"));

	// Test accessing sub-object fields.
	Test(UTF8TEXT("{{{Object/X}, {Object/Y}, {Object/Z}}}"), ANSITEXTVIEW("{1, 2, 3}"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ObjectText/X}"), ANSITEXTVIEW("1"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ObjectWithNestedText/X}"), ANSITEXTVIEW("0001"), {.bAllowSubObjectReferences = true});

	// Test array indexing
	Test(UTF8TEXT("{Array[0]}"), ANSITEXTVIEW(R"(1)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{Array[1]}"), ANSITEXTVIEW(R"(2)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{Array[2]}"), ANSITEXTVIEW(R"(3)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[0]}"), ANSITEXTVIEW(R"(X=1)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[1]}"), ANSITEXTVIEW(R"(Y=2)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[2]}"), ANSITEXTVIEW(R"(Z=3)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[0]/X}"), ANSITEXTVIEW(R"(1)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[1]/Y}"), ANSITEXTVIEW(R"(2)"), {.bAllowSubObjectReferences = true});
	Test(UTF8TEXT("{ArrayWithNestedFormat[2]/Z}"), ANSITEXTVIEW(R"(3)"), {.bAllowSubObjectReferences = true});

	// Test integer format specifiers.
	Test(UTF8TEXT("{IntegerPositive:#06x}"), ANSITEXTVIEW(R"(0x003f)"));
	Test(UTF8TEXT("{IntegerPositive:b}"), ANSITEXTVIEW(R"(111111)"));
	Test(UTF8TEXT("{IntegerPositive:B}"), ANSITEXTVIEW(R"(111111)"));
	Test(UTF8TEXT("{IntegerPositive:o}"), ANSITEXTVIEW(R"(77)"));
	Test(UTF8TEXT("{IntegerPositive:X}"), ANSITEXTVIEW(R"(3F)"));
	Test(UTF8TEXT("{IntegerPositive:+d}"), ANSITEXTVIEW(R"(+63)"));
	Test(UTF8TEXT("{IntegerPositive: d}"), ANSITEXTVIEW(R"( 63)"));
	Test(UTF8TEXT("{IntegerNegative:05d}"), ANSITEXTVIEW(R"(-0064)"));

	// Test float format specifiers.
	Test(UTF8TEXT("{Double:.1f}"), ANSITEXTVIEW(R"(123.5)"));
	Test(UTF8TEXT("{Double:e}"), ANSITEXTVIEW(R"(1.234560e+02)"));
	Test(UTF8TEXT("{Double:E}"), ANSITEXTVIEW(R"(1.234560E+02)"));
	Test(UTF8TEXT("{Double:g}"), ANSITEXTVIEW(R"(123.456)"));
	Test(UTF8TEXT("{Double:.0f}"), ANSITEXTVIEW(R"(123)"));
	Test(UTF8TEXT("{Double:a}"), ANSITEXTVIEW(R"(0x1.edd2f1a9fbe77p+6)"));
	Test(UTF8TEXT("{Double:.2}"), ANSITEXTVIEW(R"(1.2e+02)"));

	// Test the locale grouping flag end-to-end. Non-localized logs use an invariant ',' separator
	// for the integral part of decimal integers and floats; other presentations are unaffected.
	Test(UTF8TEXT("{Large:L}"), ANSITEXTVIEW(R"(1,234,567)"));
	Test(UTF8TEXT("{Large:Ld}"), ANSITEXTVIEW(R"(1,234,567)"));
	Test(UTF8TEXT("{IntegerNegative:Ld}"), ANSITEXTVIEW(R"(-64)"));
	Test(UTF8TEXT("{LargeDouble:.1Lf}"), ANSITEXTVIEW(R"(1,234,567.5)"));
	Test(UTF8TEXT("{Large:010Ld}"), ANSITEXTVIEW(R"(01,234,567)"));
	Test(UTF8TEXT("{Large:Lx}"), ANSITEXTVIEW(R"(12d687)"));

	// Test string format specifiers.
	Test(UTF8TEXT("{String:.5}"), ANSITEXTVIEW(R"("Quot)"));
	Test(UTF8TEXT("{String:>30}"), ANSITEXTVIEW(R"(         "Quote" with 4 words.)"));
	Test(UTF8TEXT("{String:*^30s}"), ANSITEXTVIEW(R"(****"Quote" with 4 words.*****)"));

	// Test format specifiers on types that use default formatting.
	Test(UTF8TEXT("{True:d}"), ANSITEXTVIEW(R"(1)"));
	Test(UTF8TEXT("{Hash:>45}"), ANSITEXTVIEW(R"(     700b0783bebf169c6d473141e82dd88c67f31ce2)"));
	Test(UTF8TEXT("{Null:^6}"), ANSITEXTVIEW(R"( null )"));
	Test(UTF8TEXT("{Object:>30}"), ANSITEXTVIEW(R"(      {"X": 1, "Y": 2, "Z": 3})"));

	// Test dynamic width and precision references.
	Test(UTF8TEXT("{Double:{Width}.{Prec}f}"), ANSITEXTVIEW(R"(                        123.46)"));
	Test(UTF8TEXT("{String:{Width}}"), ANSITEXTVIEW(R"("Quote" with 4 words.         )"));

	// Test a format specifier on a sub-object reference. Dynamic width and precision references must
	// be plain field names and cannot themselves be sub-object references.
	Test(UTF8TEXT("{Object/X:5}"), ANSITEXTVIEW(R"(    1)"), {.bAllowSubObjectReferences = true});

	// Test repeated references with different specifiers and escaped braces around specifiers.
	Test(UTF8TEXT("{Double:.1f} {Double:.3f}"), ANSITEXTVIEW(R"(123.5 123.456)"));
	Test(UTF8TEXT("{{{Double:.1f}}}"), ANSITEXTVIEW(R"({123.5})"));

	const auto TestLoc = [&Fields](const FText& FormatText, FUtf8StringView Expected, const FLogTemplateOptions& Options = {})
	{
		const TOptional<FString> Namespace = FTextInspector::GetNamespace(FormatText);
		const TOptional<FString> Key = FTextInspector::GetKey(FormatText);
		const FString& Format = FTextInspector::GetSourceStringRef(FormatText);
		TUtf8StringBuilder<64> Utf8Format(InPlace, *Format);
		FInlineLogTemplate Template(**Namespace, **Key, *Utf8Format, Options);
		TUtf8StringBuilder<1024> Message;
		Template.FormatTo(Message, Fields);
		// TODO: Requires a fix for CaptureExpressionsAndValues in LowLevelTestAdapter.h
		//CAPTURE(Format, Expected, Message);
		CHECK(Message.ToView().Equals(Expected));
	};

	// Invalid
	//TestLoc(LOCTEXT("Invalid1", "Text ` Text"), ANSITEXTVIEW(""));
	//TestLoc(LOCTEXT("Invalid2", "Text } Text"), ANSITEXTVIEW(""));
	//TestLoc(LOCTEXT("Invalid3", "Text { Text"), ANSITEXTVIEW(""));
	//TestLoc(LOCTEXT("Invalid4", "{Missing}"), ANSITEXTVIEW(""));

	// Test with an argument modifier. The plural form selected for a number depends on the culture.
	const FText PluralText = FText::FormatNamed(INVTEXT("Found {N} {N}|plural(one=error,other=errors)!"), TEXT("N"), 63);
	TestLoc(LOCTEXT("EmitterSubheaderText", "Found {IntegerPositive} {IntegerPositive}|plural(one=error,other=errors)!"), FromText(PluralText));

	// Test each of the types that can be represented by compact binary.
	TestLoc(LOCTEXT("Object", "{Object}"), ANSITEXTVIEW(R"({"X": 1, "Y": 2, "Z": 3})"));
	TestLoc(LOCTEXT("Array", "{Array}"), ANSITEXTVIEW(R"([1, 2, 3])"));
	TestLoc(LOCTEXT("Null", "{Null}"), ANSITEXTVIEW(R"(null)"));
	TestLoc(LOCTEXT("Binary", "{Binary}"), ANSITEXTVIEW(R"("AQIDBAUGBwgJCgsMDQ4PEA==")"));
	TestLoc(LOCTEXT("String", "{String}"), ANSITEXTVIEW(R"("Quote" with 4 words.)"));
	TestLoc(LOCTEXT("IntegerNegative", "{IntegerNegative}"), FromText(FText::AsNumber(-64)));
	TestLoc(LOCTEXT("IntegerPositive", "{IntegerPositive}"), FromText(FText::AsNumber(63)));
	TestLoc(LOCTEXT("Float", "{Float}"), FromText(FText::AsNumber(128.25f)));
	TestLoc(LOCTEXT("Double", "{Double}"), FromText(FText::AsNumber(123.456)));
	TestLoc(LOCTEXT("False", "{False}"), ANSITEXTVIEW(R"(false)"));
	TestLoc(LOCTEXT("True", "{True}"), ANSITEXTVIEW(R"(true)"));
	TestLoc(LOCTEXT("ObjectAttachment", "{ObjectAttachment}"), ANSITEXTVIEW(R"(cb42395cfe025324d80c31c88746d3392f330e58)"));
	TestLoc(LOCTEXT("BinaryAttachment", "{BinaryAttachment}"), ANSITEXTVIEW(R"(0ba7b01905a760046bacb86f092f291924c1f24a)"));
	TestLoc(LOCTEXT("Hash", "{Hash}"), ANSITEXTVIEW(R"(700b0783bebf169c6d473141e82dd88c67f31ce2)"));
	TestLoc(LOCTEXT("Uuid", "{Uuid}"), ANSITEXTVIEW(R"(b1718295-2b3d-3379-9948-ef46ee9de6c3)"));
	TestLoc(LOCTEXT("DateTime", "{DateTime}"), ANSITEXTVIEW(R"(2025-04-10T11:15:30.123Z)"));
	TestLoc(LOCTEXT("TimeSpan", "{TimeSpan}"), ANSITEXTVIEW(R"(+10.11:15:30.123456700)"));
	TestLoc(LOCTEXT("ObjectId", "{ObjectId}"), ANSITEXTVIEW(R"(354fa969c46eb24d1ea03026)"));
	TestLoc(LOCTEXT("CustomById", "{CustomById}"), ANSITEXTVIEW(R"({"Id":128,"Data":"ERITFBUWFxg="})"));
	TestLoc(LOCTEXT("CustomByName", "{CustomByName}"), ANSITEXTVIEW(R"({"Name":"Custom","Data":"GRobHA=="})"));

	// Strings nested in the JSON fallback are quoted for localized formats too.
	TestLoc(LOCTEXT("ObjectWithStrings", "{ObjectWithStrings}"), ANSITEXTVIEW(R"({"A": "One", "B": "Two, Three", "C": "\"Quote\" and \\Slash\\ and \tTab", "D": 4})"));
	TestLoc(LOCTEXT("ArrayWithStrings", "{ArrayWithStrings}"), ANSITEXTVIEW(R"(["One", "Two, Three", "\"Quote\""])"));
	TestLoc(LOCTEXT("ArrayWithNestedStrings", "{ArrayWithNestedStrings}"), ANSITEXTVIEW(R"([{"Name": "Inner"}, ["Deep"]])"));

	// Test an object with a $text field.
	TestLoc(LOCTEXT("ObjectText", "{ObjectText}"), ANSITEXTVIEW(R"(X=1;Y=2;Z=3)"));

	// Test an object and an array with nested $text fields.
	TestLoc(LOCTEXT("ObjectWithNestedText", "{ObjectWithNestedText}"), ANSITEXTVIEW(R"({"X": 0001, "Y": 0002, "Z": 0003})"));
	TestLoc(LOCTEXT("ArrayWithNestedText", "{ArrayWithNestedText}"), ANSITEXTVIEW(R"([0001, 0002, 0003])"));

	// Test $format fields.
	TestLoc(LOCTEXT("ObjectWithFormat", "{ObjectFormat}"), ANSITEXTVIEW(R"(X=1;Y=2;Z=3)"));
	TestLoc(LOCTEXT("ObjectWithNestedFormat", "{ObjectWithNestedFormat}"), ANSITEXTVIEW(R"(Target=(X=1;Y=2;Z=3); X=1)"));
	TestLoc(LOCTEXT("ArrayWithNestedFormat", "{ArrayWithNestedFormat}"), ANSITEXTVIEW(R"([X=1, Y=2, Z=3])"));

	// Test $locformat fields.
	TestLoc(LOCTEXT("ObjectWithLocFormatFmt", "{ObjectLocFormat}"), FromText(LocPointText));
	TestLoc(LOCTEXT("ObjectWithNestedLocFormatFmt", "{ObjectWithNestedLocFormat}"), FromText(LocNestedPointText));
	TestLoc(LOCTEXT("ArrayWithNestedLocFormatFmt", "{ArrayWithNestedLocFormat}"), ANSITEXTVIEW(R"([X=1, Y=2, Z=3])"));

	// Test accessing sub-object fields.
	TestLoc(LOCTEXT("ObjectX", "`{{Object/X}, {Object/Y}, {Object/Z}`}"), FromText(FText::Format(INVTEXT("`{{0}, {1}, {2}`}"), 1, 2, 3)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ObjectTextX", "{ObjectText/X}"), FromText(FText::AsNumber(1)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ObjectWithNestedTextX", "{ObjectWithNestedText/X}"), ANSITEXTVIEW("0001"), {.bAllowSubObjectReferences = true});

	// Test array indexing
	TestLoc(LOCTEXT("ArrayIndex0", "{Array[0]}"), FromText(FText::AsNumber(1)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayIndex1", "{Array[1]}"), FromText(FText::AsNumber(2)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayIndex2", "{Array[2]}"), FromText(FText::AsNumber(3)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex0", "{ArrayWithNestedFormat[0]}"), ANSITEXTVIEW(R"(X=1)"), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex1", "{ArrayWithNestedFormat[1]}"), ANSITEXTVIEW(R"(Y=2)"), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex2", "{ArrayWithNestedFormat[2]}"), ANSITEXTVIEW(R"(Z=3)"), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex0X", "{ArrayWithNestedFormat[0]/X}"), FromText(FText::AsNumber(1)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex1Y", "{ArrayWithNestedFormat[1]/Y}"), FromText(FText::AsNumber(2)), {.bAllowSubObjectReferences = true});
	TestLoc(LOCTEXT("ArrayWithNestedFormatIndex2Z", "{ArrayWithNestedFormat[2]/Z}"), FromText(FText::AsNumber(3)), {.bAllowSubObjectReferences = true});

	// Test format specifiers that map onto culture-aware number formatting.
	{
		const FNumberFormattingOptions TwoFractionalDigits = FNumberFormattingOptions().SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(2);
		const FNumberFormattingOptions AlwaysSign = FNumberFormattingOptions().SetAlwaysSign(true);
		const FNumberFormattingOptions EightIntegralDigits = FNumberFormattingOptions().SetMinimumIntegralDigits(8).SetUseGrouping(false);
		TestLoc(LOCTEXT("SpecDouble", "{Double:.2f}"), FromText(FText::AsNumber(123.456, &TwoFractionalDigits)));
		TestLoc(LOCTEXT("SpecSign", "{IntegerPositive:+d}"), FromText(FText::AsNumber(63, &AlwaysSign)));
		TestLoc(LOCTEXT("SpecZeroPad", "{IntegerPositive:08d}"), FromText(FText::AsNumber(63, &EightIntegralDigits)));
		TestLoc(LOCTEXT("SpecDynamicPrecision", "{Double:.{Prec}f}"), FromText(FText::AsNumber(123.456, &TwoFractionalDigits)));
	}

	// Test format specifiers that require invariant pre-formatting.
	TestLoc(LOCTEXT("SpecHex", "{IntegerPositive:#x}"), ANSITEXTVIEW(R"(0x3f)"));

	// The locale flag is implied for culture-aware formatting, so it must not change the result:
	// a numeric field formats identically with and without 'L'. Comparing the two outputs keeps this
	// assertion independent of the active culture's grouping separator.
	{
		const auto FormatLoc = [&Fields](const FText& FormatText) -> FString
		{
			const TOptional<FString> Namespace = FTextInspector::GetNamespace(FormatText);
			const TOptional<FString> Key = FTextInspector::GetKey(FormatText);
			const FString& Format = FTextInspector::GetSourceStringRef(FormatText);
			TUtf8StringBuilder<64> Utf8Format(InPlace, *Format);
			FInlineLogTemplate Template(**Namespace, **Key, *Utf8Format, {});
			TUtf8StringBuilder<64> Message;
			Template.FormatTo(Message, Fields);
			return FString(Message);
		};
		// A decimal integer keeps its raw value for culture-aware grouping with or without 'L'.
		CHECK(FormatLoc(LOCTEXT("LocLargeL", "{Large:Ld}")) == FormatLoc(LOCTEXT("LocLargePlain", "{Large}")));
		// A hex integer cannot map onto number formatting, so 'L' is dropped during invariant pre-formatting.
		CHECK(FormatLoc(LOCTEXT("LocLargeHexL", "{Large:Lx}")) == FormatLoc(LOCTEXT("LocLargeHex", "{Large:x}")));
	}

	// A no-op specifier keeps the raw numeric argument, so a format that combines a specifier with
	// an argument modifier, which a translation may introduce at runtime, still pluralizes.
	TestLoc(LOCTEXT("SpecPlural", "Found {IntegerPositive:d} {IntegerPositive:d}|plural(one=error,other=errors)!"), FromText(PluralText));

	// Test constructing a template from FText.
	{
		FText FormatText = LOCTEXT("TextFormat", "FText bWorks={True}");
		TUtf8StringBuilder<64> Format(InPlace, FormatText.ToString());
		FUniqueLogTemplate Template(FormatText, *Format);
		TUtf8StringBuilder<24> Message;
		Template.FormatTo(Message, Fields);
		CHECK(Message.ToView().Equals(ANSITEXTVIEW(R"(FText bWorks=true)")));
	}

	// Test constructing templates with field arrays when the format has a dynamic width reference.
	// The nested reference consumes one positional argument after the outer field.
	{
		using Logging::Private::FLogField;

		const double AValue = 123.456;
		const int32 WValue = 12;

		TCbWriter<256> Writer;
		Writer.AddFloat(ANSITEXTVIEW("A"), AValue);
		Writer.AddInteger(ANSITEXTVIEW("W"), WValue);
		const FCbFieldIterator TemplateFields = Writer.Save();

		const FLogField AnonymousFields[] =
		{
			{nullptr, &AValue, FLogField::Write<double>},
			{nullptr, &WValue, FLogField::Write<int32>},
		};
		FInlineLogTemplate AnonymousTemplate(UTF8TEXT("{A:{W}f}"), {}, AnonymousFields, UE_ARRAY_COUNT(AnonymousFields));
		TUtf8StringBuilder<64> AnonymousMessage;
		AnonymousTemplate.FormatTo(AnonymousMessage, TemplateFields);
		CHECK(AnonymousMessage.ToView().Equals(ANSITEXTVIEW(R"(  123.456000)")));

		const FLogField NamedFields[] =
		{
			{"A", &AValue, FLogField::Write<double>},
			{"W", &WValue, FLogField::Write<int32>},
		};
		FInlineLogTemplate NamedTemplate(UTF8TEXT("{A:{W}f}"), {}, NamedFields, UE_ARRAY_COUNT(NamedFields));
		TUtf8StringBuilder<64> NamedMessage;
		NamedTemplate.FormatTo(NamedMessage, TemplateFields);
		CHECK(NamedMessage.ToView().Equals(ANSITEXTVIEW(R"(  123.456000)")));
	}

	// Test ConvertToCommonLog with format specifiers.
	{
		const auto Convert = [](const FLogRecord& Record, FUtf8StringBuilderBase& OutFormat) -> FCbObject
		{
			TCbWriter<1024> Writer;
			Writer.BeginObject();
			Record.ConvertToCommonLog(OutFormat, Writer);
			Writer.EndObject();
			return Writer.Save().AsObject();
		};

		// A dynamic width reference is consumed by the rewrite and the field it referenced stays plain.
		{
			TCbWriter<256> Writer;
			Writer.BeginObject();
			Writer.AddFloat(ANSITEXTVIEW("A"), 123.456);
			Writer.AddInteger(ANSITEXTVIEW("W"), 10);
			Writer.EndObject();

			const UTF8CHAR* Format = UTF8TEXT("{A:{W}.2f}u");
			FInlineLogTemplate Template(Format);
			FLogRecord Record;
			Record.SetFormat(Format);
			Record.SetTemplate(Template.Get());
			Record.SetFields(Writer.Save().AsObject());

			TUtf8StringBuilder<128> OutFormat;
			FCbObject OutFields = Convert(Record, OutFormat);
			CHECK(OutFormat.ToView().Equals(ANSITEXTVIEW(R"({A}u)")));
			CHECK(OutFields[ANSITEXTVIEW("A")][ANSITEXTVIEW("$value")].AsDouble() == 123.456);
			CHECK(OutFields[ANSITEXTVIEW("A")][ANSITEXTVIEW("$text")].AsString().Equals(ANSITEXTVIEW(R"(    123.46)")));
			CHECK(OutFields[ANSITEXTVIEW("W")].AsInt32() == 10);

			// Round-trip: a record rebuilt from the converted format and fields formats the same message.
			TUtf8StringBuilder<128> Message;
			Record.FormatMessageTo(Message);
			CHECK(Message.ToView().Equals(ANSITEXTVIEW(R"(    123.46u)")));

			FLogRecord Rebuilt;
			Rebuilt.SetFormat(*OutFormat);
			Rebuilt.SetFields(FCbObject(OutFields));
			TUtf8StringBuilder<128> RebuiltMessage;
			Rebuilt.FormatMessageTo(RebuiltMessage);
			CHECK(RebuiltMessage.ToView().Equals(Message.ToView()));
		}

		// The first occurrence of a repeated reference provides the specifier for $text.
		{
			TCbWriter<256> Writer;
			Writer.BeginObject();
			Writer.AddFloat(ANSITEXTVIEW("X"), 123.456);
			Writer.EndObject();

			FLogRecord Record;
			Record.SetFormat(UTF8TEXT("{X:.1f} {X:.3f}"));
			Record.SetFields(Writer.Save().AsObject());

			TUtf8StringBuilder<128> OutFormat;
			FCbObject OutFields = Convert(Record, OutFormat);
			CHECK(OutFormat.ToView().Equals(ANSITEXTVIEW(R"({X} {X})")));
			CHECK(OutFields[ANSITEXTVIEW("X")][ANSITEXTVIEW("$value")].AsDouble() == 123.456);
			CHECK(OutFields[ANSITEXTVIEW("X")][ANSITEXTVIEW("$text")].AsString().Equals(ANSITEXTVIEW(R"(123.5)")));
		}

		// A specifier on an array keeps the array in $value, and a specifier on an object keeps the
		// object's fields and overrides its $text.
		{
			TCbWriter<256> Writer;
			Writer.BeginObject();
			Writer.BeginArray(ANSITEXTVIEW("Arr"));
			Writer.AddInteger(1);
			Writer.AddInteger(2);
			Writer.AddInteger(3);
			Writer.EndArray();
			Writer.BeginObject(ANSITEXTVIEW("Obj"));
			Writer.AddInteger(ANSITEXTVIEW("X"), 1);
			Writer.AddString(ANSITEXTVIEW("$text"), ANSITEXTVIEW("X-ONE"));
			Writer.EndObject();
			Writer.EndObject();

			FLogRecord Record;
			Record.SetFormat(UTF8TEXT("{Arr:>15} {Obj:>10}"));
			Record.SetFields(Writer.Save().AsObject());

			TUtf8StringBuilder<128> OutFormat;
			FCbObject OutFields = Convert(Record, OutFormat);
			CHECK(OutFormat.ToView().Equals(ANSITEXTVIEW(R"({Arr} {Obj})")));
			CHECK(OutFields[ANSITEXTVIEW("Arr")][ANSITEXTVIEW("$value")].AsArrayView().Num() == 3);
			CHECK(OutFields[ANSITEXTVIEW("Arr")][ANSITEXTVIEW("$text")].AsString().Equals(ANSITEXTVIEW(R"(      [1, 2, 3])")));
			CHECK(OutFields[ANSITEXTVIEW("Obj")][ANSITEXTVIEW("X")].AsInt32() == 1);
			CHECK(OutFields[ANSITEXTVIEW("Obj")][ANSITEXTVIEW("$text")].AsString().Equals(ANSITEXTVIEW(R"(     X-ONE)")));
		}

		// Records without specifiers convert exactly as before.
		{
			TCbWriter<256> Writer;
			Writer.BeginObject();
			Writer.AddInteger(ANSITEXTVIEW("A"), 1);
			Writer.AddString(ANSITEXTVIEW("B"), ANSITEXTVIEW("s"));
			Writer.EndObject();

			FLogRecord Record;
			Record.SetFormat(UTF8TEXT("{A} {B}"));
			Record.SetFields(Writer.Save().AsObject());

			TUtf8StringBuilder<128> OutFormat;
			FCbObject OutFields = Convert(Record, OutFormat);
			CHECK(OutFormat.ToView().Equals(ANSITEXTVIEW(R"({A} {B})")));
			CHECK(OutFields[ANSITEXTVIEW("A")].AsInt32() == 1);
			CHECK(OutFields[ANSITEXTVIEW("B")].AsString().Equals(ANSITEXTVIEW(R"(s)")));
		}

		// A localized record strips specifiers but keeps backtick escapes and argument modifiers,
		// and the first occurrence of the field carries the specifier.
		{
			TCbWriter<256> Writer;
			Writer.BeginObject();
			Writer.AddInteger(ANSITEXTVIEW("N"), 63);
			Writer.EndObject();

			FLogRecord Record;
			Record.SetFormat(UTF8TEXT("`{N`} {N:#x} {N}|plural(one=error,other=errors)"));
			Record.SetTextNamespace(TEXT("StructuredLogFormatTest"));
			Record.SetTextKey(TEXT("ConvertToCommonLogLoc"));
			Record.SetFields(Writer.Save().AsObject());

			TUtf8StringBuilder<128> OutFormat;
			FCbObject OutFields = Convert(Record, OutFormat);
			CHECK(OutFormat.ToView().Equals(ANSITEXTVIEW(R"(`{N`} {N} {N}|plural(one=error,other=errors))")));
			CHECK(OutFields[ANSITEXTVIEW("N")][ANSITEXTVIEW("$value")].AsInt32() == 63);
			CHECK(OutFields[ANSITEXTVIEW("N")][ANSITEXTVIEW("$text")].AsString().Equals(ANSITEXTVIEW(R"(0x3f)")));
		}
	}
}

} // UE

#undef LOCTEXT_NAMESPACE

#endif // WITH_TESTS
