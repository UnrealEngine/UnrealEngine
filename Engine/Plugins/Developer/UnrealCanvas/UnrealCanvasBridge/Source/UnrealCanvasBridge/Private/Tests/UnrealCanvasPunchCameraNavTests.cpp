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

#endif // WITH_AUTOMATION_TESTS
