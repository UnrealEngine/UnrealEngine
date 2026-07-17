// Copyright Epic Games, Inc. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NavLogTestFlags.h"
#include "NavLogTypes.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogMakeWidgetRefTest,
	"SlateNav.Types.MakeWidgetRef", NavLogTest::Flags)

bool FNavLogMakeWidgetRefTest::RunTest(const FString&)
{
	TSharedRef<STextBlock> Text = SNew(STextBlock);
	FNavLogWidgetRef Ref = NavLogTypes::MakeWidgetRef(&Text.Get());
	TestEqual(TEXT("Class name is STextBlock"), Ref.ClassName, FString(TEXT("STextBlock")));
	TestFalse(TEXT("WidgetId non-empty"), Ref.WidgetId.IsEmpty());

	FNavLogWidgetRef Null = NavLogTypes::MakeWidgetRef(nullptr);
	TestEqual(TEXT("Null class name empty"), Null.ClassName, FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavLogDefaultFiltersTest,
	"SlateNav.Types.DefaultEnabledEventTypes", NavLogTest::Flags)

bool FNavLogDefaultFiltersTest::RunTest(const FString&)
{
	const TBitArray<> Bits = NavLogTypes::DefaultEnabledEventTypes();
	auto On = [&Bits](ENavLogEventType T){ return Bits[(int32)T]; };

	TestTrue (TEXT("FocusReceived on"),     On(ENavLogEventType::FocusReceived));
	TestTrue (TEXT("FocusChanging on"),     On(ENavLogEventType::FocusChanging));
	TestTrue (TEXT("FocusLost on"),         On(ENavLogEventType::FocusLost));
	TestTrue (TEXT("AttemptNavigation on"), On(ENavLogEventType::AttemptNavigation));
	TestTrue (TEXT("ExecuteNavigation on"), On(ENavLogEventType::ExecuteNavigation));
	TestFalse(TEXT("Input off"),            On(ENavLogEventType::Input));
	return true;
}
#endif
