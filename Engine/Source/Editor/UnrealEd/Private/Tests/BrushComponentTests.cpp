// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Components/BrushComponent.h"
#include "Engine/Engine.h"
#include "Engine/Polys.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "Misc/AssertionMacros.h"
#include "Model.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/AutomationEditorCommon.h"
#include "Tests/EnsureScope.h"

// A brush whose model has no polygon list still gets its scene proxy, which draws the body setup, and the
// component reports the missing list once through ensureMsgf; a model with a polygon list reports nothing.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBrushComponentModelWithoutPolygonListTest, "System.Editor.UnrealEd.BrushComponent.ModelWithoutPolygonList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBrushComponentModelWithoutPolygonListTest::RunTest(const FString& Parameters)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	UTEST_NOT_NULL(TEXT("Created world"), World);

	ATriggerVolume* Volume = World->SpawnActor<ATriggerVolume>();
	UTEST_NOT_NULL(TEXT("Created volume"), Volume);
	UBrushComponent* Component = Volume->GetBrushComponent();
	UTEST_NOT_NULL(TEXT("Volume has a brush component"), Component);

	// Proxies made here never enter a scene, so they are freed by hand where the renderer would free them
	auto DeleteProxy = [](FPrimitiveSceneProxy* Proxy)
	{
		if (Proxy)
		{
			ENQUEUE_RENDER_COMMAND(DeleteBrushTestProxy)([Proxy](FRHICommandListImmediate&) { delete Proxy; });
			FlushRenderingCommands();
		}
	};

	// The guard reports through ensureMsgf, which fires once per call site per process, so each scope re-arms it first
	const auto IsPolygonListEnsure = [](const FEnsureHandlerArgs& Args)
	{
		return Args.Message && FCString::Strstr(Args.Message, TEXT("no polygon list")) != nullptr;
	};

	const bool bDrawsBrushWireframe = GEngine->ShouldDrawBrushWireframe(Volume);
	if (!bDrawsBrushWireframe)
	{
		AddInfo(TEXT("Brush wireframes are off in this editor session; the proxy controls are skipped"));
	}

	// A model without a polygon list, as a cooked source or a shared template leaves it
	UModel* HollowModel = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
	HollowModel->Initialize();
	UTEST_NULL(TEXT("The no-argument model initialization leaves the polygon list unset"), HollowModel->Polys.Get());
	Volume->Brush = HollowModel;
	Component->Brush = HollowModel;
	{
#if !UE_BUILD_SHIPPING
		// The ensure breaks into an attached debugger before the scope's handler runs
		TGuardValue<bool> IgnoreDebugger(GIgnoreDebugger, true);
#endif
#if DO_ENSURE
		ResetEnsureState();
#endif
		FEnsureScope EnsureScope(IsPolygonListEnsure);
		FPrimitiveSceneProxy* HollowProxy = Component->CreateSceneProxy();
		if (bDrawsBrushWireframe)
		{
			TestNotNull(TEXT("Scene proxy for a brush model without a polygon list"), HollowProxy);
		}
		DeleteProxy(HollowProxy);
#if DO_ENSURE
		TestEqual(TEXT("The missing polygon list was reported once"), EnsureScope.GetCount(), 1);
#endif
	}

	// The same component with a model that has a polygon list: the proxy as before, no report
	UModel* Model = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
	Model->Initialize(Volume, true);
	UTEST_NOT_NULL(TEXT("The owner initialization creates the polygon list"), Model->Polys.Get());
	Component->Brush = Model;
	{
#if DO_ENSURE
		ResetEnsureState();
#endif
		FEnsureScope EnsureScope(IsPolygonListEnsure);
		FPrimitiveSceneProxy* Proxy = Component->CreateSceneProxy();
		if (bDrawsBrushWireframe)
		{
			TestNotNull(TEXT("Scene proxy for a brush model with a polygon list"), Proxy);
		}
		DeleteProxy(Proxy);
#if DO_ENSURE
		TestEqual(TEXT("No report for a brush model with a polygon list"), EnsureScope.GetCount(), 0);
#endif
	}

	World->DestroyActor(Volume);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
