// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/MonoVideoDeviceTokenParser.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest1, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Success",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest1::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{TakeNumber}_{UserId}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, TakeNumber, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("Take Number matches"), TakeNumber, Parser.GetTakeNumber());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest2, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Fail",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest2::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{TakeNumber}_{UserId}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, TakeNumber, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest3, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Postfix.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest3::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{UserId}_{Any}");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_TestingAnythingHere"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest4, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Postfix.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest4::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{UserId}_");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_TestingAnythingHere"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest5, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Postfix.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest5::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{UserId}_{0}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, UserId, CustomString });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest6, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Postfix.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest6::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{UserId}_{0}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, UserId, InvalidCustomString });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest7, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Prefix.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest7::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{Any}_{SlateName}_{UserId}");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("TestingAnythingHere_{0}_{1}"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest8, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Prefix.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest8::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("_{SlateName}_{UserId}");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("TestingAnythingHere_{0}_{1}"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest9, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Prefix.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest9::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{0}_{SlateName}_{UserId}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { CustomString, SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest10, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Prefix.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest10::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{0}_{SlateName}_{UserId}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { InvalidCustomString, SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest11, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Mid.SuccessAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest11::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{Any}_{UserId}");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_TestingAnythingHere_{1}"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest12, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Mid.FailAny",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest12::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{UserId}");

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_TestingAnythingHere_{1}"), { SlateName, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest13, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Mid.SuccessCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest13::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{0}_{UserId}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, CustomString, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest14, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.Mid.FailCustom",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest14::RunTest(const FString& Parameters)
{
	FString CustomString = TEXT("CustomString");

	FString InputFormat = FString::Format(TEXT("{SlateName}_{0}_{UserId}"), { CustomString });

	FString SlateName = TEXT("SlateName");
	FString UserId = TEXT("UserId");

	FString InvalidCustomString = TEXT("InvalidCustomString");
	FString FormattedValue = FString::Format(TEXT("{0}_{1}_{2}"), { SlateName, InvalidCustomString, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse fail"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest15, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.DifferentDelimiterFailure",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest15::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}_{TakeNumber}-{UserId}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}-{2}"), { SlateName, TakeNumber, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest16, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.DifferentDelimiterSuccess",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest16::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}-{UserId}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;
	FString UserId = TEXT("UserId");

	FString FormattedValue = FString::Format(TEXT("{0}_{1}-{2}"), { SlateName, TakeNumber, UserId });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestNotEqual(TEXT("Slate Name doesn't match"), SlateName, Parser.GetSlateName());
	TestEqual(TEXT("User ID matches"), UserId, Parser.GetUserId());
	
	FString ExpectedSlateName = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });
	TestEqual(TEXT("Slate name matches"), ExpectedSlateName, Parser.GetSlateName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest17, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.SingleTokenValue",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest17::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("{SlateName}");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}"), { SlateName });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestEqual(TEXT("Slate Name matches"), SlateName, Parser.GetSlateName());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest18, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.SingleValue",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest18::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("TestingString");
	FString TestingString = TEXT("TestingString");

	int32 NoTakeNumber = INDEX_NONE;

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(TestingString));
	TestTrue(TEXT("Parse succeeded"), Parser.Parse());
	TestTrue(TEXT("Slate Name empty"), Parser.GetSlateName().IsEmpty());
	TestEqual(TEXT("Take Number invalid"), NoTakeNumber, Parser.GetTakeNumber());
	TestTrue(TEXT("User Id empty"), Parser.GetUserId().IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest19, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.EmptyString",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest19::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest20, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.MultipleDelimiters",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest20::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("______");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMonoVideoDeviceTokenParserTest21, "CaptureManager.MonoVideoLiveLinkDevice.TokenParser.SingleDelimiter",
								 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMonoVideoDeviceTokenParserTest21::RunTest(const FString& Parameters)
{
	FString InputFormat = TEXT("_");

	FString SlateName = TEXT("SlateName");
	int32 TakeNumber = 10;

	FString FormattedValue = FString::Format(TEXT("{0}_{1}"), { SlateName, TakeNumber });

	FMonoVideoDeviceTokenParser Parser(MoveTemp(InputFormat), MoveTemp(FormattedValue));
	TestFalse(TEXT("Parse failed"), Parser.Parse());

	return true;
}