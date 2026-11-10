// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "HolePunch/UnrealCanvasHolePunchBinding.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::UnrealCanvasBridge::Tests::PunchCameraNav
{
	const TCHAR* OrbitRect = TEXT("{\"seq\":1,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,"
		"\"view\":\"mesh\",\"file\":\"C:/meshes/chair.glb\",\"hash\":\"a\",\"nav\":\"orbit\",\"file2\":\"C:/meshes/table.glb\",\"hash2\":\"b\","
		"\"extra\":[{\"x\":200,\"y\":0,\"w\":50,\"h\":50,\"vis\":true,\"view\":\"mesh\",\"file\":\"C:/meshes/lamp.glb\",\"hash\":\"c\",\"nav\":\"fly\"},"
		"{\"x\":300,\"y\":0,\"w\":50,\"h\":50,\"vis\":true,\"view\":\"mesh\",\"file\":\"C:/meshes/rug.glb\",\"hash\":\"d\"}]}");

	const TCHAR* FlyRect = TEXT("{\"seq\":2,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,"
		"\"view\":\"mesh\",\"file\":\"C:/meshes/chair.glb\",\"hash\":\"a\",\"nav\":\"fly\"}");

	const TCHAR* StandInRect = TEXT("{\"seq\":3,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,"
		"\"view\":\"mesh\",\"file\":\"C:/meshes/chair.glb\",\"hash\":\"a\",\"file2\":\"C:/meshes/table.glb\",\"hash2\":\"b\","
		"\"standInCam\":{\"loc\":[0.5,1,0.1],\"look\":[0,0,0.05]}}");

	const TCHAR* HalfStandInRect = TEXT("{\"seq\":4,\"x\":0,\"y\":0,\"w\":100,\"h\":100,\"dpr\":1,\"vis\":true,"
		"\"view\":\"mesh\",\"file\":\"C:/meshes/chair.glb\",\"hash\":\"a\",\"standInCam\":{\"loc\":[0.5,1,0.1]}}");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchCameraNav,
	"UnrealCanvas.HolePunch.CameraNav",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchCameraNav::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::PunchCameraNav;

	TStrongObjectPtr<UUnrealCanvasHolePunchBinding> Binding(NewObject<UUnrealCanvasHolePunchBinding>());
	TestTrue(TEXT("The punch says its surfaces follow a camera mode"), Binding->GetPunchFeatures().Contains(TEXT("\"cameraNav\"")));

	Binding->SetRect(OrbitRect);
	const FUnrealCanvasHolePunchRect Orbiting = Binding->GetLatest();
	TestEqual(TEXT("The surface takes its camera mode"), Orbiting.Nav, FString(TEXT("orbit")));
	TestEqual(TEXT("A wipe's second side navigates as its first"), UUnrealCanvasHolePunchBinding::WipeSideB(Orbiting).Nav, FString(TEXT("orbit")));
	const TArray<FUnrealCanvasHolePunchRect> Surfaces = Binding->GetSurfaces();
	if (TestEqual(TEXT("Both extra surfaces are parsed"), Surfaces.Num(), 2))
	{
		TestEqual(TEXT("An extra surface takes its own camera mode"), Surfaces[0].Nav, FString(TEXT("fly")));
		TestTrue(TEXT("A surface without one has none, so it flies as before"), Surfaces[1].Nav.IsEmpty());
	}

	Binding->SetRect(FlyRect);
	const FUnrealCanvasHolePunchRect Flying = Binding->GetLatest();
	TestEqual(TEXT("A new mode replaces the old one"), Flying.Nav, FString(TEXT("fly")));
	TestEqual(TEXT("The camera mode is not part of what the surface shows"),
		UUnrealCanvasHolePunchBinding::MakeSignature(Flying), UUnrealCanvasHolePunchBinding::MakeSignature(Orbiting));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealCanvasPunchStandInCamera,
	"UnrealCanvas.HolePunch.StandInCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealCanvasPunchStandInCamera::RunTest(const FString& Parameters)
{
	using namespace UE::UnrealCanvasBridge::Tests::PunchCameraNav;

	TStrongObjectPtr<UUnrealCanvasHolePunchBinding> Binding(NewObject<UUnrealCanvasHolePunchBinding>());
	Binding->SetRect(FlyRect);
	const FUnrealCanvasHolePunchRect Plain = Binding->GetLatest();
	TestFalse(TEXT("A surface with no page view standing in has no stand-in camera"), Plain.bHasStandInCamera);

	Binding->SetRect(StandInRect);
	const FUnrealCanvasHolePunchRect StandingIn = Binding->GetLatest();
	TestTrue(TEXT("The page view's camera is taken"), StandingIn.bHasStandInCamera);
	TestEqual(TEXT("Its camera, in framing units"), StandingIn.StandInCameraLocation, FVector(0.5, 1.0, 0.1));
	TestEqual(TEXT("Its pivot, in framing units"), StandingIn.StandInCameraLookAt, FVector(0.0, 0.0, 0.05));
	TestFalse(TEXT("A wipe's second side shows other content, which the page view did not stand in for"),
		UUnrealCanvasHolePunchBinding::WipeSideB(StandingIn).bHasStandInCamera);
	TestEqual(TEXT("The stand-in camera is not part of what the surface shows"),
		UUnrealCanvasHolePunchBinding::MakeSignature(StandingIn), UUnrealCanvasHolePunchBinding::MakeSignature(Plain));

	Binding->SetRect(HalfStandInRect);
	TestFalse(TEXT("A stand-in camera without its pivot is none"), Binding->GetLatest().bHasStandInCamera);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
