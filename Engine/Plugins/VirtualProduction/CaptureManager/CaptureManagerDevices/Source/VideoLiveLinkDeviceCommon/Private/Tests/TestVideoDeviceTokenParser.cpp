// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/VideoDeviceTokenParser.h"

#include "Misc/AutomationTest.h"

static const TArray<FString::ElementType> Delimiters =
{
	'-',
	'_',
	'.',
	'/'
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest1, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Success",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest1::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{TakeNumber}_{Name}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, TakeNumber, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Take Number matches"), TakeNumber, Parser.GetTakeNumber());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest2, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Fail",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest2::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{TakeNumber}_{Name}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, TakeNumber, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest3, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Postfix.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest3::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{Name}_{Any}");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_TestingAnythingHere"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest4, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Postfix.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest4::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{Name}_");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_TestingAnythingHere"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest5, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Postfix.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest5::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{Name}_{0}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, Name, CustomString });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest6, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Postfix.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest6::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{Name}_{0}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, Name, InvalidCustomString });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest7, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Prefix.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest7::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{Any}_{SlateName}_{Name}");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("TestingAnythingHere_{0}_{1}"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest8, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Prefix.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest8::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("_{SlateName}_{Name}");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("TestingAnythingHere_{0}_{1}"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest9, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Prefix.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest9::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{0}_{SlateName}_{Name}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { CustomString, SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest10, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Prefix.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest10::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{0}_{SlateName}_{Name}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { InvalidCustomString, SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest11, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Mid.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest11::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{Any}_{Name}");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_TestingAnythingHere_{1}"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest12, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Mid.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest12::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{Name}");

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_TestingAnythingHere_{1}"), { SlateName, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest13, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Mid.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest13::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{0}_{Name}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, CustomString, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Name matches"), Name, Parser.GetName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest14, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.Mid.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest14::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{0}_{Name}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString Name = TEXT("Name");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, InvalidCustomString, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest15, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.DifferentDelimiter1Success",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest15::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{TakeNumber}-{Name}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}-{2}"), { SlateName, TakeNumber, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest16, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.DifferentDelimiterFailure",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest16::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}-{Name}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}-{2}"), { SlateName, TakeNumber, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());
	
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest17, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.SingleTokenValue",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest17::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}"), { SlateName });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest18, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.SingleValue",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest18::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("TestingString");
	FString TestingString = TEXT("TestingString");

	int32 NoTakeNumber = INDEX_NONE;

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(TestingString), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestTrue(TEXT("Slate Name empty"), Parser.GetSlateName().IsEmpty());
	TestEqual(TEXT("Take Number invalid"), NoTakeNumber, Parser.GetTakeNumber());
	TestTrue(TEXT("Name empty"), Parser.GetName().IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest19, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.EmptyString",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest19::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest20, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.MultipleDelimiters",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest20::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("______");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest21, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.SingleDelimiter",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest21::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("_");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVideoDeviceTokenParserTest22, "CaptureManager.VideoLiveLinkDeviceCommon.TokenParser.DifferentDelimiter2Success",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FVideoDeviceTokenParserTest22::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}/{TakeNumber}-{Name}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString Name = TEXT("Name");

	FString FormattedValue = FString::Format(TEXT("{0}/{1}-{2}"), { SlateName, TakeNumber, Name });

	FVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue), Delimiters);
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());

	return true;
}
