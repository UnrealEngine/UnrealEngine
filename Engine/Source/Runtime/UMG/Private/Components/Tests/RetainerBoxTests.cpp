// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/RetainerBox.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UMGComponentTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

// InitPhaseCount keeps at least one phase, as SRetainerWidget uses the phase count as a modulus.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerBoxInitPhaseCountIsClampedTest,
		"System.Engine.UMG.Components.RetainerBox.InitPhaseCountIsClamped",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRetainerBoxInitPhaseCountIsClampedTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::ComponentTestHelpers::FRetainerBoxAccess;

	TStrongObjectPtr<URetainerBox> RetainerBox(NewObject<URetainerBox>(GetTransientPackage()));
	FRetainerBoxAccess::CallInitPhaseCount(*RetainerBox, 0);
	TestEqual(TEXT("A phase count of 0 is clamped to 1"), RetainerBox->GetPhaseCount(), 1);
	FRetainerBoxAccess::CallInitPhaseCount(*RetainerBox, 3);
	TestEqual(TEXT("A valid phase count is kept"), RetainerBox->GetPhaseCount(), 3);
	return true;
}

// A single phase only ever renders on phase 0: clamping an invalid phase count also resets a phase set before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerBoxInitPhaseCountResetsPhaseTest,
		"System.Engine.UMG.Components.RetainerBox.InitPhaseCountResetsPhaseWhenClamped",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRetainerBoxInitPhaseCountResetsPhaseTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::ComponentTestHelpers::FRetainerBoxAccess;

	TStrongObjectPtr<URetainerBox> RetainerBox(NewObject<URetainerBox>(GetTransientPackage()));
	FRetainerBoxAccess::CallInitPhase(*RetainerBox, 1);
	FRetainerBoxAccess::CallInitPhaseCount(*RetainerBox, 0);
	TestEqual(TEXT("The phase count is clamped to 1"), RetainerBox->GetPhaseCount(), 1);
	TestEqual(TEXT("The phase is reset to 0, the only phase of a single-phase retainer"), RetainerBox->GetPhase(), 0);

	FRetainerBoxAccess::CallInitPhase(*RetainerBox, 2);
	FRetainerBoxAccess::CallInitPhaseCount(*RetainerBox, 3);
	TestEqual(TEXT("A phase within a valid phase count is kept"), RetainerBox->GetPhase(), 2);
	return true;
}

// SetRenderingPhase applies the same rule as InitPhaseCount: clamping an invalid phase count resets the phase to 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRetainerBoxSetRenderingPhaseResetsPhaseTest,
		"System.Engine.UMG.Components.RetainerBox.SetRenderingPhaseResetsPhaseWhenClamped",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRetainerBoxSetRenderingPhaseResetsPhaseTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<URetainerBox> RetainerBox(NewObject<URetainerBox>(GetTransientPackage()));
	RetainerBox->SetRenderingPhase(2, 0);
	TestEqual(TEXT("The phase count is clamped to 1"), RetainerBox->GetPhaseCount(), 1);
	TestEqual(TEXT("The phase is reset to 0, the only phase of a single-phase retainer"), RetainerBox->GetPhase(), 0);

	RetainerBox->SetRenderingPhase(2, 3);
	TestEqual(TEXT("A phase within a valid phase count is kept"), RetainerBox->GetPhase(), 2);
	TestEqual(TEXT("A valid phase count is kept"), RetainerBox->GetPhaseCount(), 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
