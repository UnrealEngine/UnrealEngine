// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PlayCheckDriveToolset.h"
#include "PlayCheckPlayers.h"

#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include <limits>

// DriveAlongPath's own arguments are checked before any player is resolved, and UpdateRoute and GetRouteStatus name a drive, so these
// need no play session.
BEGIN_DEFINE_SPEC(FPlayCheckRouteToolsetSpec,
	"AIAssistant.Toolsets.PlayCheck.DriveAlongPathSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void TestRaises(const TCHAR* What, TFunction<void()> Call, const TCHAR* ExpectedSubstring)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler Handler;
		Handler.CaptureErrorsIn(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s: error mentions '%s' (got: %s)"), What, ExpectedSubstring, *Handler.GetException()),
			Handler.GetException().Contains(ExpectedSubstring));
	}

	static FPlayCheckRoutePoint MakePoint(const double X, const double Y, const double Radius = 0.0)
	{
		FPlayCheckRoutePoint Point;
		Point.Location = FVector(X, Y, 0.0);
		Point.Radius = Radius;
		return Point;
	}

	static FPlayCheckRouteOptions MakeOptions(const TFunctionRef<void(FPlayCheckRouteOptions&)> Change)
	{
		FPlayCheckRouteOptions Options;
		Change(Options);
		return Options;
	}

END_DEFINE_SPEC(FPlayCheckRouteToolsetSpec)

void FPlayCheckRouteToolsetSpec::Define()
{
	Describe("DriveAlongPath refuses bad arguments by name", [this]()
	{
		It("needs exactly one of Points and PlayerRoutes", [this]()
		{
			TestRaises(TEXT("neither"), []() { UPlayCheckDriveToolset::DriveAlongPath(); }, TEXT("pass Points, e.g."));
			TestRaises(TEXT("both"), []()
				{
					FPlayCheckPlayerRoute Route;
					Route.Player = 1;
					Route.Points = { MakePoint(100.0, 0.0) };
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) }), TOptional<FPlayCheckRouteOptions>(), TOptional<TArray<int32>>(),
						TArray<FPlayCheckPlayerRoute>({ Route }));
				}, TEXT("pass Points or PlayerRoutes, not both"));
			TestRaises(TEXT("players with player routes"), []()
				{
					FPlayCheckPlayerRoute Route;
					Route.Player = 1;
					Route.Points = { MakePoint(100.0, 0.0) };
					UPlayCheckDriveToolset::DriveAlongPath(TOptional<TArray<FPlayCheckRoutePoint>>(), TOptional<FPlayCheckRouteOptions>(), TArray<int32>({ 1 }),
						TArray<FPlayCheckPlayerRoute>({ Route }));
				}, TEXT("Players goes with Points"));
		});

		It("needs points it can walk", [this]()
		{
			TestRaises(TEXT("no points"), []() { UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>()); }, TEXT("at least one point"));
			TestRaises(TEXT("a location"), []()
				{
					FPlayCheckRoutePoint NotFinite = MakePoint(0.0, 0.0);
					NotFinite.Location->Y = std::numeric_limits<double>::quiet_NaN();
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0), NotFinite }));
				}, TEXT("points[1]: the location must be finite"));
			TestRaises(TEXT("a point with no location"), []()
				{
					FPlayCheckRoutePoint NoLocation;
					NoLocation.Radius = 40.0;
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0), NoLocation }));
				}, TEXT("points[1] has no location"));
			TestRaises(TEXT("a radius"), []() { UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0, -5.0) })); }, TEXT("points[0]: the radius"));
			TestRaises(TEXT("a player's own route"), []()
				{
					FPlayCheckPlayerRoute Route;
					Route.Player = 2;
					UPlayCheckDriveToolset::DriveAlongPath(TOptional<TArray<FPlayCheckRoutePoint>>(), TOptional<FPlayCheckRouteOptions>(), TOptional<TArray<int32>>(),
						TArray<FPlayCheckPlayerRoute>({ Route }));
				}, TEXT("player 2's route: a route needs at least one point"));
			TestRaises(TEXT("a player named twice"), []()
				{
					FPlayCheckPlayerRoute Route;
					Route.Player = 1;
					Route.Points = { MakePoint(100.0, 0.0) };
					UPlayCheckDriveToolset::DriveAlongPath(TOptional<TArray<FPlayCheckRoutePoint>>(), TOptional<FPlayCheckRouteOptions>(), TOptional<TArray<int32>>(),
						TArray<FPlayCheckPlayerRoute>({ Route, Route }));
				}, TEXT("player 1 is named more than once"));
		});

		It("needs options in range", [this]()
		{
			const TArray<FPlayCheckRoutePoint> Points = { MakePoint(100.0, 0.0) };
			TestRaises(TEXT("a timeout over the route cap"), [Points]()
				{
					UPlayCheckDriveToolset::DriveAlongPath(Points, MakeOptions([](FPlayCheckRouteOptions& Options) { Options.TimeoutSeconds = 301.0; }));
				}, TEXT("TimeoutSeconds must not exceed 300"));
			TestRaises(TEXT("no speed"), [Points]()
				{
					UPlayCheckDriveToolset::DriveAlongPath(Points, MakeOptions([](FPlayCheckRouteOptions& Options) { Options.Speed = 0.0; }));
				}, TEXT("Speed must be more than 0 and at most 1"));
			TestRaises(TEXT("over full speed"), [Points]()
				{
					UPlayCheckDriveToolset::DriveAlongPath(Points, MakeOptions([](FPlayCheckRouteOptions& Options) { Options.Speed = 1.5; }));
				}, TEXT("Speed must be more than 0 and at most 1"));
			TestRaises(TEXT("a stall window"), [Points]()
				{
					UPlayCheckDriveToolset::DriveAlongPath(Points, MakeOptions([](FPlayCheckRouteOptions& Options) { Options.StallSeconds = 0.1; }));
				}, TEXT("StallSeconds must be 0.25..60"));
			TestRaises(TEXT("a radius"), [Points]()
				{
					UPlayCheckDriveToolset::DriveAlongPath(Points, MakeOptions([](FPlayCheckRouteOptions& Options) { Options.AcceptRadius = -1.0; }));
				}, TEXT("AcceptRadius must be 0"));
		});

		It("needs something playing once its arguments are good", [this]()
		{
			if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
			{
				AddInfo(TEXT("a play session is live, so the refusal for none cannot be checked"));
				return;
			}
			TestRaises(TEXT("no play session"), []() { UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) })); }, TEXT("Nothing is playing"));
		});
		It("refuses a look option it cannot use", [this]()
		{
			TestRaises(TEXT("a look location"), []()
				{
					FPlayCheckRouteOptions Options;
					Options.Look = EPlayCheckRouteLook::Target;
					Options.LookLocation = FVector(0.0, 0.0, std::numeric_limits<double>::infinity());
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) }), Options);
				}, TEXT("LookLocation must be finite"));
			TestRaises(TEXT("Target with nothing to look at"), []()
				{
					FPlayCheckRouteOptions Options;
					Options.Look = EPlayCheckRouteLook::Target;
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) }), Options);
				}, TEXT("give one"));
			TestRaises(TEXT("a look location without Target"), []()
				{
					FPlayCheckRouteOptions Options;
					Options.LookLocation = FVector::ZeroVector;
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) }), Options);
				}, TEXT("go with Look Target"));
		});

		It("takes the world origin as a look location", [this]()
		{
			if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
			{
				AddInfo(TEXT("a play session is live, so the origin cannot be checked against the refusal for none"));
				return;
			}
			TestRaises(TEXT("Target on the origin"), []()
				{
					FPlayCheckRouteOptions Options;
					Options.Look = EPlayCheckRouteLook::Target;
					Options.LookLocation = FVector::ZeroVector;
					UPlayCheckDriveToolset::DriveAlongPath(TArray<FPlayCheckRoutePoint>({ MakePoint(100.0, 0.0) }), Options);
				}, TEXT("Nothing is playing"));
		});
	});

	Describe("UpdateRoute and GetRouteStatus name a route", [this]()
	{
		It("refuses a drive that does not exist, and bad points", [this]()
		{
			TestRaises(TEXT("an unknown drive"), []() { UPlayCheckDriveToolset::UpdateRoute(987654, { MakePoint(100.0, 0.0) }); }, TEXT("no running drive has id 987654"));
			TestRaises(TEXT("no points"), []() { UPlayCheckDriveToolset::UpdateRoute(987654, {}); }, TEXT("at least one point"));
			TestRaises(TEXT("an unknown route"), []() { UPlayCheckDriveToolset::GetRouteStatus(987654); }, TEXT("no running or recently finished route has id 987654"));
		});
	});
}

#endif
