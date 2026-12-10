// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Colors/VerseColor.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "Misc/AutomationTest.h"
#include "Verse/TelemetryChannel.h"
#include "Verse/TelemetryCounter.h"
#include "Verse/TelemetryEvent.h"
#include "Verse/TelemetryGauge.h"
#include "Verse/TelemetryHistogram.h"
#include "Verse/TelemetryModule.h"
#include "Verse/TelemetryUpDownCounter.h"

namespace UE::VerseTelemetry::Tests
{
	// The factories build the instrument's log natively, so check it matches log{ Channel := Channel }
	template<typename InstrumentType>
	void TestInstrument(FAutomationTestBase& Test, const TCHAR* What, TNonNullPtr<InstrumentType> Instrument, UClass* ChannelClass)
	{
		Test.TestEqual(FString::Printf(TEXT("%s channel"), What), Instrument->Channel.Get().AsUEClassChecked(), ChannelClass);

		const verse::log& Logger = *Instrument->Logger.Get();
		Test.TestEqual(FString::Printf(TEXT("%s log channel"), What), Logger.Channel.Get().AsUEClassChecked(), ChannelClass);
		Test.TestEqual(FString::Printf(TEXT("%s log level"), What), Logger.DefaultLevel.Get(), Elog_level::Normal);
		Test.TestEqual(FString::Printf(TEXT("%s log duration"), What), Logger.Duration.Get(), -1.0);

		const verse::color& Color = Logger.Color.Get();
		Test.TestTrue(FString::Printf(TEXT("%s log color is white"), What), Color.R == 1.0 && Color.G == 1.0 && Color.B == 1.0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTelemetryFactoriesTest,
	"System.Verse.Telemetry.Factories",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FVerseTelemetryFactoriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseTelemetry::Tests;

	UClass* ChannelClass = verse::telemetry_channel::StaticClass();
	const verse::subtype<verse::telemetry_channel> Channel(ChannelClass);

	TestInstrument(*this, TEXT("Counter"), verse::Telemetry::MakeTelemetryCounter(Channel), ChannelClass);
	TestInstrument(*this, TEXT("Up/down counter"), verse::Telemetry::MakeTelemetryUpDownCounter(Channel), ChannelClass);
	TestInstrument(*this, TEXT("Gauge"), verse::Telemetry::MakeTelemetryGauge(Channel), ChannelClass);
	TestInstrument(*this, TEXT("Histogram"), verse::Telemetry::MakeTelemetryHistogram(Channel), ChannelClass);
	TestInstrument(*this, TEXT("Event"), verse::Telemetry::MakeTelemetryEvent(Channel), ChannelClass);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
