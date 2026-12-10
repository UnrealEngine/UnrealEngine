// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFResultPropertiesTests.h"

#include "MTFResultProperties.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFResultPropertiesTests)

void UMTFResultProperties_ListAndText::RunTest_Implementation(UModularTestSuite* Suite)
{
	UE::MTF::FMTFResultProperties Properties;
	TEST_ASSERT_TRUE(TEXT("a new list is empty"), Properties.IsEmpty());
	TEST_ASSERT_EQUAL_STRING(TEXT("an empty list has no text"), Properties.ToText(), FString());

	Properties.Set(TEXT("fps"), TEXT("30"));
	Properties.Set(TEXT("loss"), TEXT("5"));
	TEST_ASSERT_EQUAL_INT(TEXT("two keys give two entries"), Properties.GetEntries().Num(), 2);
	TEST_ASSERT_EQUAL_STRING(TEXT("entries come out in insertion order"), Properties.ToText(), TEXT("fps=30 loss=5"));

	Properties.Set(TEXT("fps"), TEXT("60"));
	TEST_ASSERT_EQUAL_INT(TEXT("setting a key again adds no entry"), Properties.GetEntries().Num(), 2);
	TEST_ASSERT_EQUAL_STRING(TEXT("setting a key again replaces its value and keeps its place"), Properties.ToText(), TEXT("fps=60 loss=5"));

	const FString* const Fps = Properties.Find(TEXT("fps"));
	TEST_REQUIRE_TRUE(TEXT("Find returns an existing key"), Fps != nullptr);
	TEST_ASSERT_EQUAL_STRING(TEXT("Find returns the current value"), *Fps, TEXT("60"));
	TEST_ASSERT_TRUE(TEXT("Find returns null for a missing key"), Properties.Find(TEXT("missing")) == nullptr);

	Properties.Set(FString(), TEXT("ignored"));
	TEST_ASSERT_EQUAL_INT(TEXT("an empty key is ignored"), Properties.GetEntries().Num(), 2);

	Properties.Set(TEXT("net mode=\"x\""), TEXT("a"));
	TEST_ASSERT_TRUE(TEXT("blanks, '=' and quotes in a key become '_'"), Properties.Find(TEXT("net_mode__x_")) != nullptr);

	Properties.Reset();
	TEST_ASSERT_TRUE(TEXT("Reset empties the list"), Properties.IsEmpty());
	TEST_ASSERT_EQUAL_STRING(TEXT("Reset leaves no text"), Properties.ToText(), FString());

	Properties.Set(TEXT("empty"), FString());
	Properties.Set(TEXT("spaced"), TEXT("a b"));
	Properties.Set(TEXT("quoted"), TEXT("say \"hi\""));
	Properties.Set(TEXT("plain"), TEXT("x=1"));
	TEST_ASSERT_EQUAL_STRING(TEXT("empty, blank and quote values are quoted with escaped quotes; plain values are not"), Properties.ToText(), TEXT("empty=\"\" spaced=\"a b\" quoted=\"say \\\"hi\\\"\" plain=x=1"));

	// A line break must not split the log line, and a backslash must not read as an escape
	Properties.Reset();
	Properties.Set(TEXT("lines"), TEXT("a\nb\r\nc"));
	Properties.Set(TEXT("path"), TEXT("C:\\temp"));
	Properties.Set(TEXT("trailing"), TEXT("end\\"));
	Properties.Set(TEXT("mixed"), TEXT("\\n \"q\""));
	const FString Text = Properties.ToText();
	TEST_ASSERT_EQUAL_STRING(TEXT("line breaks and backslashes are escaped inside quotes, backslash first"), Text, TEXT("lines=\"a\\nb\\r\\nc\" path=\"C:\\\\temp\" trailing=\"end\\\\\" mixed=\"\\\\n \\\"q\\\"\""));
	TEST_ASSERT_FALSE(TEXT("the text holds no raw line break"), Text.Contains(TEXT("\n")) || Text.Contains(TEXT("\r")));
}

void UMTFResultProperties_RunningTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	TEST_ASSERT_TRUE(TEXT("the test starts without properties"), GetResultProperties().IsEmpty());

	SetResultProperty(TEXT("fps"), TEXT("30"));
	TEST_ASSERT_TRUE(TEXT("the running-test function finds this test"), UE::MTF::SetRunningTestProperty(TEXT("loss"), TEXT("5")));
	TEST_ASSERT_EQUAL_STRING(TEXT("both ways add to this test's result, in order"), GetResultProperties().ToText(), TEXT("fps=30 loss=5"));

	// A second instance of this class stands for the next test of a run: the executor calls ClearResultProperties when a test starts
	UMTFResultProperties_RunningTest* const NextTest = NewObject<UMTFResultProperties_RunningTest>(GetTransientPackage());
	TEST_REQUIRE_TRUE(TEXT("a second test instance is created"), NextTest != nullptr);
	NextTest->SetResultProperty(TEXT("fps"), TEXT("60"));
	TEST_ASSERT_TRUE(TEXT("a test's properties stay off another test"), GetResultProperties().Find(TEXT("fps")) != nullptr && *GetResultProperties().Find(TEXT("fps")) == TEXT("30"));
	NextTest->ClearDiagnostics();
	TEST_ASSERT_FALSE(TEXT("clearing diagnostics mid-test keeps its properties"), NextTest->GetResultProperties().IsEmpty());
	NextTest->ClearResultProperties();
	TEST_ASSERT_TRUE(TEXT("starting a test clears its properties"), NextTest->GetResultProperties().IsEmpty());
}
