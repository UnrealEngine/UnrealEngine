// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularNativeTestHost.h"

#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "MTFTestContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularNativeTestHost)

namespace UE::MTF::Private
{
	// Twin of the feature support the engine computes when it lists tests, which it does not expose.
	static EAutomationTestFlags GetAvailableFeatures()
	{
		EAutomationTestFlags AvailableFeatures = EAutomationTestFlags_FeatureMask;

		if (FPlatformProperties::SupportsWindowedMode())
		{
			const bool bUsingNullRHI = FParse::Param(FCommandLine::Get(), TEXT("nullrhi")) || IsRunningCommandlet() || IsRunningDedicatedServer();
			if (bUsingNullRHI)
			{
				AvailableFeatures &= ~EAutomationTestFlags::NonNullRHI;
			}
		}

		if (FApp::IsUnattended())
		{
			AvailableFeatures &= ~EAutomationTestFlags::RequiresUser;
		}

		return AvailableFeatures;
	}
}

void UModularNativeTestHost::Bind(FAutomationTestBase& InNativeTest, FName InOwningModule)
{
	NativeTest = &InNativeTest;
	OwningModule = InOwningModule;
	Rows.Reset();
	bRowsBuilt = false;
}

void UModularNativeTestHost::Unbind()
{
	AbandonRow();

	NativeTest = nullptr;
	Rows.Reset();
	bRowsBuilt = false;
}

FAutomationTestBase* UModularNativeTestHost::GetNativeTest() const
{
	return NativeTest;
}

FName UModularNativeTestHost::GetOwningModule() const
{
	return OwningModule;
}

bool UModularNativeTestHost::EnumerateRowPaths(TArray<FString>& OutRowPaths)
{
	BuildRowsIfNeeded();

	for (const FAutomationTestInfo& Row : Rows)
	{
		OutRowPaths.Add(Row.GetFullTestPath());
	}

	return true;
}

bool UModularNativeTestHost::UsesOwnTestPaths() const
{
	return true;
}

void UModularNativeTestHost::RunRow(const FString& RowPath, UModularTestSuite* Suite)
{
	bEngineBeganRow = false;

	const FAutomationTestInfo* Row = FindRow(RowPath);
	if (Row == nullptr)
	{
		AddError(FString::Printf(TEXT("No row %ls in %ls."), *RowPath, NativeTest ? *NativeTest->GetBeautifiedTestName() : TEXT("<unbound host>")));
		return;
	}

	// The engine's environment check takes the row's parameters, which ShouldSkip's whole-test check cannot see.
	FString EnvironmentReason;
	bool bWarn = false;
	if (!FAutomationTestFramework::Get().CanRunTestInEnvironment(Row->GetTestName(), &EnvironmentReason, &bWarn))
	{
		MarkSkipped(EnvironmentReason);
		return;
	}

	if (!FAutomationTestFramework::Get().BeginHostedTest(Row->GetTestName(), RowPath))
	{
		AddError(FString::Printf(TEXT("The automation framework refused to start %ls; see the LogAutomationTest error above."), *RowPath));
		return;
	}

	// The engine starts whichever test holds the name, and it keeps the first of two tests registered under one name.
	if (FAutomationTestFramework::Get().GetCurrentTest() != NativeTest)
	{
		FAutomationTestExecutionInfo DiscardedInfo;
		FAutomationTestFramework::Get().EndHostedTest(DiscardedInfo);

		AddError(FString::Printf(TEXT("Another test is registered as %ls, so the engine ran it instead of %ls; give the two tests different class names."), *NativeTest->GetTestName(), *RowPath));
		return;
	}

	bRowActive = true;
	bEngineBeganRow = true;
}

FString UModularNativeTestHost::GetUnavailableFeatureReason(EAutomationTestFlags TestFlags, EAutomationTestFlags AvailableFeatures)
{
	const EAutomationTestFlags RequiredFeatures = TestFlags & EAutomationTestFlags_FeatureMask;

	// The engine lists a test when any one of the features it names is available, not all of them.
	if (RequiredFeatures == EAutomationTestFlags::None || EnumHasAnyFlags(RequiredFeatures, AvailableFeatures))
	{
		return FString();
	}

	TArray<FString> MissingFeatures;

	if (EnumHasAnyFlags(RequiredFeatures, EAutomationTestFlags::NonNullRHI))
	{
		MissingFeatures.Add(TEXT("a rendering RHI (NonNullRHI)"));
	}

	if (EnumHasAnyFlags(RequiredFeatures, EAutomationTestFlags::RequiresUser))
	{
		MissingFeatures.Add(TEXT("an attended session (RequiresUser)"));
	}

	return FString::Printf(TEXT("The test needs %ls, which this process does not have."), *FString::Join(MissingFeatures, TEXT(" or ")));
}

bool UModularNativeTestHost::IsJudgedByEngine() const
{
	return true;
}

bool UModularNativeTestHost::ConsumeEngineBeganRow()
{
	const bool bBegan = bEngineBeganRow;
	bEngineBeganRow = false;

	return bBegan;
}

FString UModularNativeTestHost::GetControllerTestName(const FString& RowPath) const
{
	const FAutomationTestInfo* Row = FindRow(RowPath);

	return Row ? Row->GetTestName() : RowPath;
}

EAutomationTestFlags UModularNativeTestHost::GetRowFlags(const FString& RowPath) const
{
	const FAutomationTestInfo* Row = FindRow(RowPath);

	return Row ? Row->GetTestFlags() : EAutomationTestFlags::None;
}

void UModularNativeTestHost::AbandonRow()
{
	if (!bRowActive)
	{
		return;
	}

	FinishRow();
}

FText UModularNativeTestHost::GetDisplayName_Implementation() const
{
	return FText::FromString(NativeTest ? NativeTest->GetBeautifiedTestName() : GetClass()->GetName());
}

EMTFTestContext UModularNativeTestHost::GetRequiredContext_Implementation() const
{
	if (NativeTest == nullptr)
	{
		return EMTFTestContext::None;
	}

	// MTF's context bits are FAutomation's application-context bits, one for one.
	const EAutomationTestFlags ContextFlags = NativeTest->GetTestFlags() & UE::MTF::ToFAutomationFlags(UE::MTF::All);

	return static_cast<EMTFTestContext>(static_cast<uint8>(ContextFlags));
}

bool UModularNativeTestHost::ShouldSkip_Implementation(FString& OutReason) const
{
	if (NativeTest == nullptr)
	{
		OutReason = TEXT("The host is not bound to a test.");
		return true;
	}

	if (EnumHasAnyFlags(NativeTest->GetTestFlags(), EAutomationTestFlags::Disabled))
	{
		OutReason = TEXT("The test is flagged Disabled.");
		return true;
	}

	// A context MTF does not model maps to no required context, which would let the test run anywhere.
	const EAutomationTestFlags ApplicationContexts = NativeTest->GetTestFlags() & EAutomationTestFlags_ApplicationContextMask;
	if (ApplicationContexts != EAutomationTestFlags::None && !EnumHasAnyFlags(ApplicationContexts, UE::MTF::ToFAutomationFlags(UE::MTF::All)))
	{
		OutReason = TEXT("The test runs only in a program, where modular tests do not run.");
		return true;
	}

	const FString FeatureReason = GetUnavailableFeatureReason(NativeTest->GetTestFlags(), UE::MTF::Private::GetAvailableFeatures());
	if (!FeatureReason.IsEmpty())
	{
		OutReason = FeatureReason;
		return true;
	}

	// Its network commands need the worker's multi-device loop, which never runs for an executor's row, so they would be dropped and the row could pass.
	if (NativeTest->GetRequiredDeviceNum() > 1)
	{
		OutReason = FString::Printf(TEXT("The test needs %u devices; a hosted row runs in one process."), NativeTest->GetRequiredDeviceNum());
		return true;
	}

	// The environment check belongs to the row, not the test: RunRow runs it with the row's own parameters.
	return false;
}

float UModularNativeTestHost::GetPhaseTimeout_Implementation() const
{
	// The engine gives these tests no per-test timeout, and a ported test must not get a tighter one.
	return TNumericLimits<float>::Max();
}

bool UModularNativeTestHost::IsTestComplete_Implementation()
{
	if (!Super::IsTestComplete_Implementation())
	{
		return false;
	}

	if (bRowActive)
	{
		FinishRow();
	}

	return true;
}

void UModularNativeTestHost::Teardown_Implementation(UModularTestSuite* Suite)
{
	AbandonRow();

	Super::Teardown_Implementation(Suite);
}

void UModularNativeTestHost::BuildRowsIfNeeded() const
{
	if (bRowsBuilt || NativeTest == nullptr)
	{
		return;
	}

	NativeTest->GenerateTestNames(Rows);
	bRowsBuilt = true;
}

const FAutomationTestInfo* UModularNativeTestHost::FindRow(const FString& RowPath) const
{
	BuildRowsIfNeeded();

	return Rows.FindByPredicate([&RowPath](const FAutomationTestInfo& Row)
	{
		return Row.GetFullTestPath() == RowPath;
	});
}

void UModularNativeTestHost::FinishRow()
{
	bRowActive = false;

	FAutomationTestExecutionInfo EngineInfo;
	const bool bPassed = FAutomationTestFramework::Get().EndHostedTest(EngineInfo);

	// The engine already judged this row, expected messages included, so its entries are copied as they are.
	bool bHasEngineError = false;
	for (const FAutomationExecutionEntry& Entry : EngineInfo.GetEntries())
	{
		switch (Entry.Event.Type)
		{
			case EAutomationEventType::Error:
				bHasEngineError = true;
				AddError(Entry.Event.Message);
				break;
			case EAutomationEventType::Warning:
				AddWarning(Entry.Event.Message);
				break;
			case EAutomationEventType::Info:
				AddInfo(Entry.Event.Message);
				break;
		}
	}

	for (const FAutomationTelemetryData& Item : EngineInfo.TelemetryItems)
	{
		AddTelemetryData(Item.DataPoint, Item.Measurement, Item.Context);
	}

	for (const FString& Item : EngineInfo.AnalyticsItems)
	{
		AddAnalyticsItem(Item);
	}

	if (!bPassed && !bHasEngineError)
	{
		AddError(TEXT("Test returned false without recording an error."));
	}
}
