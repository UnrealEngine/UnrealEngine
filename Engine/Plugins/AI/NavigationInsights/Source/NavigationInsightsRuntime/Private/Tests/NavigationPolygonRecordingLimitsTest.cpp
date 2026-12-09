// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPolygonRecordingControl.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavigationTileDebug.h"
#include "Templates/UnrealTemplate.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRecordingLimitsTest,
	"System.Navigation.Insights.DirtyStats.RecordingControl.LimitsLifetime",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRecordingLimitsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	const int32 LocalWindow = GetNavigationTileDebugWindow();
	const int32 LocalBandwidth = GetNavigationTileDebugBytesPerSecond();
	FPolygonRecordingIdentity Identity{FGuid::NewGuid(), FGuid::NewGuid()};
	FPolygonRecordingChannel Channel{true, false};
	bool bApply = true;
	FPolygonRecordingOperations Operations;
	Operations.RuntimeId = FGuid::NewGuid();
	Operations.GetIdentity = [&Identity]()
	{
		return Identity;
	};
	Operations.ReadChannel = [&Channel]()
	{
		return Channel;
	};
	Operations.ToggleChannel = [&Channel, &bApply](bool bEnabled)
	{
		if (bApply)
		{
			Channel.bEnabled = bEnabled;
		}
	};
	Operations.CloseViewerWindows = []()
	{
	};
	Operations.ClearEditorViewpoints = []()
	{
	};
	Operations.ApplyRecordingLimits = SetNavigationTileRecordingLimits;
	Operations.ClearRecordingLimits = ClearNavigationTileRecordingLimits;
	Operations.bRecordingSupported = true;
	FNavigationPolygonRecordingRequestMessage Request;
	Request.RequestId = FGuid::NewGuid();
	Request.SessionId = Identity.SessionId;
	Request.InstanceId = Identity.InstanceId;
	Request.RuntimeId = Operations.RuntimeId;
	Request.ControlClientId = FGuid::NewGuid();
	Request.MutationSequence = 1;
	Request.bEnabled = true;
	Request.bSetRecordingLimits = true;
	Request.PolygonWindowTiles = 3;
	Request.PolygonBytesPerSecond = 4096;
	FNavigationPolygonRecordingControl Control(MoveTemp(Operations));
	ON_SCOPE_EXIT
	{
		Control.Shutdown();
	};
	Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Armed recording leaves local area intact"), GetNavigationTileDebugWindow(), LocalWindow);
	Control.RecordingStarted();
	TestEqual(TEXT("Recording applies editor area"), GetNavigationTileDebugWindow(), 3);
	TestEqual(TEXT("Recording applies editor bandwidth"), GetNavigationTileDebugBytesPerSecond(), 4096);

	Request.RequestId = FGuid::NewGuid();
	Request.MutationSequence = 2;
	Request.PolygonWindowTiles = 7;
	Request.PolygonBytesPerSecond = 8192;
	const FPolygonRecordingPublication Updated = Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Active recording applies changed area"), GetNavigationTileDebugWindow(), 7);
	TestEqual(TEXT("Readback reports actual bandwidth"), Updated.Status.PolygonBytesPerSecond, 8192);

	Request.MutationSequence = 1;
	Request.PolygonWindowTiles = 3;
	Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Delayed retry preserves newer limits"), GetNavigationTileDebugWindow(), 7);

	Request.MutationSequence = 3;
	Request.PolygonWindowTiles = 0;
	const FPolygonRecordingPublication Invalid = Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Invalid area rejects the mutation"), Invalid.Status.Reason,
		ENavigationPolygonRecordingReason::InvalidMutation);
	TestEqual(TEXT("Invalid mutation preserves applied limits"), GetNavigationTileDebugWindow(), 7);

	Request.PolygonWindowTiles = 7;
	Request.bEnabled = false;
	bApply = false;
	const FPolygonRecordingPublication Failed = Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Failed disable reports channel failure"), Failed.Status.Reason,
		ENavigationPolygonRecordingReason::ApplyFailed);
	TestEqual(TEXT("Failed disable restores active limits"), GetNavigationTileDebugWindow(), 7);
	bApply = true;

	Control.RecordingStopped();
	TestEqual(TEXT("Stop restores local area"), GetNavigationTileDebugWindow(), LocalWindow);
	TestEqual(TEXT("Stop restores local bandwidth"), GetNavigationTileDebugBytesPerSecond(), LocalBandwidth);
	Control.RecordingStarted();
	TestEqual(TEXT("Restart restores the retained editor preference"), GetNavigationTileDebugWindow(), 7);
	Request.MutationSequence = 4;
	Control.HandleLocalRequest(Request);
	TestEqual(TEXT("Disable restores local area"), GetNavigationTileDebugWindow(), LocalWindow);
	Request.bEnabled = true;
	Request.MutationSequence = 5;
	Control.HandleLocalRequest(Request);
	Identity.SessionId = FGuid::NewGuid();
	Control.Clear();
	TestEqual(TEXT("Session reset restores local area"), GetNavigationTileDebugWindow(), LocalWindow);

	return !HasAnyErrors();
}

#endif
