// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CommonUIRichTextData.h"
#include "Tests/CommonUITestHelpers.h"

// InlineIconSet is content data and is null on the class default object (and on any rich text data asset that does not set it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonUIRichTextDataNullIconSetTest, "CommonUI.RichText.CommonUIRichTextData.NullInlineIconSet",
	UE::CommonUI::Test::DefaultTestFlags)
bool FCommonUIRichTextDataNullIconSetTest::RunTest(const FString& Parameters)
{
	UCommonUIRichTextData* RichTextData = GetMutableDefault<UCommonUIRichTextData>();
	TestEqual(TEXT("The icon map of rich text data without an icon set is empty"), RichTextData->GetIconMap().Num(), 0);
	TestNull(TEXT("FindIcon on rich text data without an icon set returns null"),
		RichTextData->FindIcon(FName(TEXT("SomeIcon"))));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
