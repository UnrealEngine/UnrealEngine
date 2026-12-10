// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PlayCheckDriveToolset.h"

#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include <limits>

// AimAt's own arguments are checked before any player is resolved, so these need no play session.
BEGIN_DEFINE_SPEC(FPlayCheckAimToolsetSpec,
	"AIAssistant.Toolsets.PlayCheck.AimAtSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void TestRaises(const TCHAR* What, TFunction<void()> Call, const TCHAR* ExpectedSubstring)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s: error mentions '%s' (got: %s)"), What, ExpectedSubstring, *Handler.GetException()),
			Handler.GetException().Contains(ExpectedSubstring));
	}

END_DEFINE_SPEC(FPlayCheckAimToolsetSpec)

void FPlayCheckAimToolsetSpec::Define()
{
	Describe("AimAt refuses bad arguments by name", [this]()
	{
		It("needs exactly one target, and a finite location", [this]()
		{
			TestRaises(TEXT("no target"), []() { UPlayCheckDriveToolset::AimAt(); }, TEXT("set exactly one of Actor"));
			TestRaises(TEXT("both targets"), []() { UPlayCheckDriveToolset::AimAt(TEXT("Cube"), FVector(0.0, 0.0, 100.0)); }, TEXT("set exactly one of Actor"));
			TestRaises(TEXT("location"), []()
				{
					// Assigned, not constructed: FVector's constructor checks for NaN itself in builds with NaN diagnostics on.
					FVector NotFinite(ForceInit);
					NotFinite.X = std::numeric_limits<double>::quiet_NaN();
					UPlayCheckDriveToolset::AimAt(TEXT(""), NotFinite);
				}, TEXT("Location must be finite"));
		});

		It("needs a tolerance and frames within range", [this]()
		{
			TestRaises(TEXT("zero tolerance"), []() { UPlayCheckDriveToolset::AimAt(TEXT("Cube"), TOptional<FVector>(), 0.0f); }, TEXT("tolerance must be 0.1..30"));
			TestRaises(TEXT("wide tolerance"), []() { UPlayCheckDriveToolset::AimAt(TEXT("Cube"), TOptional<FVector>(), 45.0f); }, TEXT("tolerance must be 0.1..30"));
			TestRaises(TEXT("no frames"), []() { UPlayCheckDriveToolset::AimAt(TEXT("Cube"), TOptional<FVector>(), 1.0f, 0); }, TEXT("Frames must be 1..7200"));
			TestRaises(TEXT("frames ceiling"), []() { UPlayCheckDriveToolset::AimAt(TEXT("Cube"), TOptional<FVector>(), 1.0f, 7201); }, TEXT("Frames must be 1..7200"));
		});
	});
}

#endif
