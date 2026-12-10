// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Insights/NetworkingProfiler/Widgets/SNetworkWasteView.h"
#include "Insights/NetworkingProfiler/Tests/NetworkingInsightsTestNames.h"
#include "Misc/AutomationTest.h"

namespace UE::Insights::NetworkingProfiler
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetPropertyTreeTest, UE::Insights::Automation::TestNames::GetNetworkingInsightsUnitTestName() + TEXT("PropertyWasteTree"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FNetPropertyTreeTest::RunTest(const FString& Parameters)
{
	const auto MakeSample = [](const TCHAR* StateName, const TCHAR* PropertyName, uint64 Polls)
	{
		FNetWastePropertyItem Sample;
		Sample.ClassName = NetWaste_Private::GetPropertyClassName(StateName);
		Sample.Name = PropertyName;
		Sample.PollCount = Polls;
		return Sample;
	};
	const uint64 LargeCount = uint64(1) << 32;
	TArray<FNetWastePropertyItem> Samples;
	Samples.Add(MakeSample(TEXT("Controller_C_State"), TEXT("Report"), LargeCount));
	Samples.Add(MakeSample(TEXT("Controller_C_State"), TEXT("Report"), 8));
	Samples.Last().StateNameIndex = 40;
	Samples.Last().PropertyNameIndex = 50;
	Samples.Add(MakeSample(TEXT("Controller_C_LifetimeConditionals"), TEXT("Owner"), 12));
	Samples.Add(MakeSample(TEXT("Component_State"), TEXT("Report"), 10));
	const TArray<TSharedPtr<FNetWastePropertyItem>> Classes = NetWaste_Private::BuildPropertyTree(Samples);
	TestEqual(TEXT("States group into classes"), Classes.Num(), 2);
	if (Classes.Num() != 2)
	{
		return false;
	}
	const FNetWastePropertyItem& Controller = *Classes[0];
	TestEqual(TEXT("Generated state suffix is removed"), Controller.Name, FString(TEXT("Controller_C")));
	TestEqual(TEXT("Duplicate trace name IDs collapse into one property"), Controller.Children.Num(), 2);
	TestEqual(TEXT("Class totals preserve 64-bit counts"), Controller.PollCount, LargeCount + 20);
	if (Controller.Children.Num() != 2)
	{
		return false;
	}
	const FNetWastePropertyItem& Report = *Controller.Children[0];
	TestEqual(TEXT("Property label is the searchable member name"), Report.Name, FString(TEXT("Report")));
	TestEqual(TEXT("Matching properties aggregate across instances"), Report.PollCount, LargeCount + 8);
	TestEqual(TEXT("Identically named property in another class remains separate"), Classes[1]->Children.Num(), 1);
	TestEqual(TEXT("Other class has its own poll count"), Classes[1]->Children[0]->PollCount, uint64(10));
	Samples.Reset();
	TestTrue(TEXT("Empty selection produces no classes"), NetWaste_Private::BuildPropertyTree(Samples).IsEmpty());
	TestEqual(TEXT("Unknown state names stay intact"), NetWaste_Private::GetPropertyClassName(TEXT("CustomFragment")), FString(TEXT("CustomFragment")));
	TestEqual(TEXT("Only trailing state suffix is removed"), NetWaste_Private::GetPropertyClassName(TEXT("Some_State_Class_State")), FString(TEXT("Some_State_Class")));
	return !HasAnyErrors();
}

} // namespace UE::Insights::NetworkingProfiler

#endif
