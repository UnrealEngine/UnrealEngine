// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Components/BrushComponent.h"
#include "Engine/Engine.h"
#include "Engine/Polys.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "Model.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "Tests/AutomationEditorCommon.h"

// A brush whose model has no polygon list still gets its scene proxy, which draws the body setup, and the
// component warns in the log about the missing list; a model with a polygon list warns about nothing.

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

	const bool bDrawsBrushWireframe = GEngine->ShouldDrawBrushWireframe(Volume);
	if (!bDrawsBrushWireframe)
	{
		AddInfo(TEXT("Brush wireframes are off in this editor session; the proxy controls are skipped"));
	}

	// A model without a polygon list, as a cooked source or a shared template leaves it; the warning is expected exactly
	// once over the whole test, so the model with a polygon list below must not add one
	UModel* ModelWithoutPolys = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
	ModelWithoutPolys->Initialize();
	UTEST_NULL(TEXT("The no-argument model initialization leaves the polygon list unset"), ModelWithoutPolys->Polys.Get());
	Volume->Brush = ModelWithoutPolys;
	Component->Brush = ModelWithoutPolys;
	AddExpectedMessage(TEXT("which has no polygon list"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FPrimitiveSceneProxy* ProxyWithoutPolys = Component->CreateSceneProxy();
		if (bDrawsBrushWireframe)
		{
			TestNotNull(TEXT("Scene proxy for a brush model without a polygon list"), ProxyWithoutPolys);
		}
		DeleteProxy(ProxyWithoutPolys);
	}

	// The same component with a model that has a polygon list: the proxy as before, no warning
	UModel* Model = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
	Model->Initialize(Volume, true);
	UTEST_NOT_NULL(TEXT("The owner initialization creates the polygon list"), Model->Polys.Get());
	Component->Brush = Model;
	{
		FPrimitiveSceneProxy* Proxy = Component->CreateSceneProxy();
		if (bDrawsBrushWireframe)
		{
			TestNotNull(TEXT("Scene proxy for a brush model with a polygon list"), Proxy);
		}
		DeleteProxy(Proxy);
	}

	World->DestroyActor(Volume);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
