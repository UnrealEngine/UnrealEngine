// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/PlanarReflectionComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "LegacyScreenPercentageDriver.h"
#include "Misc/AutomationTest.h"
#include "PostProcess/PostProcessTonemap.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "ReflectionEnvironmentSceneExtension.h"
#include "SceneRenderBuilder.h"
#include "SceneRendering.h"
#include "SceneView.h"
#include "Tests/AutomationCommon.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewFamilyRenderInputs.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

namespace UE::ViewFamilyRenderInputsTests
{
	const FIntPoint TargetSize(64, 64);

	/** Returns the game world's scene if it can run these tests, which take render inputs from the scene's shared state. */
	FScene* GetTestScene(FAutomationTestBase& Test)
	{
		UWorld* World = AutomationCommon::GetAnyGameWorld();
		FScene* Scene = World && World->Scene ? World->Scene->GetRenderScene() : nullptr;
		if (!Scene)
		{
			Test.AddError(TEXT("Needs a game world with a scene, run with -game"));
			return nullptr;
		}

		// Creating render inputs takes the scene's pending custom render passes, which these tests never render.
		if (!Scene->CustomRenderPassRendererInputs.IsEmpty())
		{
			Test.AddError(TEXT("The scene has pending custom render passes, which these tests would take without rendering"));
			return nullptr;
		}

		return Scene;
	}

	UTextureRenderTarget2D* CreateRenderTarget()
	{
		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>();
		RenderTarget->InitAutoFormat(TargetSize.X, TargetSize.Y);
		RenderTarget->UpdateResourceImmediate(true);
		return RenderTarget;
	}

	/** Adds a view to the family. The family owns it. */
	FSceneView& AddView(FSceneViewFamilyContext& ViewFamily)
	{
		FSceneViewInitOptions ViewInitOptions;
		ViewInitOptions.ViewFamily = &ViewFamily;
		ViewInitOptions.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, TargetSize));
		ViewInitOptions.ViewOrigin = FVector::ZeroVector;
		ViewInitOptions.ViewRotationMatrix = FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_HALF_PI * 0.5f, 1.0f, 1.0f, 10.0f);

		FSceneView* View = new FSceneView(ViewInitOptions);
		View->StartFinalPostprocessSettings(ViewInitOptions.ViewOrigin);
		View->EndFinalPostprocessSettings(ViewInitOptions);
		ViewFamily.Views.Add(View);
		return *View;
	}

	FSceneViewFamily::ConstructionValues MakeFamilyValues(UTextureRenderTarget2D& RenderTarget, FScene& Scene)
	{
		return FSceneViewFamily::ConstructionValues(RenderTarget.GameThread_GetRenderTargetResource(), &Scene, FEngineShowFlags(ESFIM_Game))
			.SetTime(FGameTime::GetTimeSinceAppStart());
	}

	bool RenderNothing(FRDGBuilder&, const FSceneRenderFunctionInputs&)
	{
		return true;
	}
}

/** Render inputs created before a flush executes the builder's renderers survive the flush and render after it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewFamilyRenderInputsFlushTest, "System.Renderer.ViewFamilyRenderInputs.InputsCreatedBeforeFlush", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FViewFamilyRenderInputsFlushTest::RunTest(const FString& Parameters)
{
	using namespace UE::ViewFamilyRenderInputsTests;

	FScene* Scene = GetTestScene(*this);
	if (!Scene)
	{
		return false;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(CreateRenderTarget());

	FSceneViewFamilyContext FirstFamily(MakeFamilyValues(*RenderTarget, *Scene));
	FirstFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(FirstFamily, 1.0f));
	AddView(FirstFamily);

	// Path tracing can't share a builder execution with other renderers, so adding this family needs a flush.
	FSceneViewFamilyContext SecondFamily(MakeFamilyValues(*RenderTarget, *Scene));
	SecondFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(SecondFamily, 1.0f));
	SecondFamily.EngineShowFlags.AsMutable<FLightingShowFlags>().SetPathTracing(true);
	AddView(SecondFamily);

	FSceneRenderBuilder SceneRenderBuilder(Scene);
	SceneRenderBuilder.AddRenderer(SceneRenderBuilder.CreateRenderInputs(&FirstFamily), &RenderNothing);

	FViewFamilyRenderInputs* SecondInputs = SceneRenderBuilder.CreateRenderInputs(&SecondFamily);
	TestFalse(TEXT("The second family is incompatible with the first"), SceneRenderBuilder.IsCompatible(SecondFamily.EngineShowFlags));

	SceneRenderBuilder.FlushIfIncompatible(SecondFamily.EngineShowFlags);

	std::atomic<bool> bRendered = false;
	SceneRenderBuilder.AddRenderer(SecondInputs, [&bRendered](FRDGBuilder&, const FSceneRenderFunctionInputs&)
	{
		bRendered = true;
		return true;
	});
	SceneRenderBuilder.Execute();
	FlushRenderingCommands();

	TestTrue(TEXT("Inputs created before the flush rendered after it"), bRendered.load());
	return true;
}

/** A post process texture whose resource is replaced after its view family's render inputs are created renders with the new resource. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewFamilyRenderInputsReplacedPostProcessTextureTest, "System.Renderer.ViewFamilyRenderInputs.ReplacedPostProcessTextureResource", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FViewFamilyRenderInputsReplacedPostProcessTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::ViewFamilyRenderInputsTests;

	FScene* Scene = GetTestScene(*this);
	if (!Scene)
	{
		return false;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(CreateRenderTarget());

	TStrongObjectPtr<UTexture2D> Texture(UTexture2D::CreateTransient(4, 4));
	Texture->UpdateResource();
	FlushRenderingCommands();

	FSceneViewFamilyContext ViewFamily(MakeFamilyValues(*RenderTarget, *Scene));
	ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));

	// The bloom dirt mask is captured whatever the platform and settings, so this runs everywhere.
	FSceneView& View = AddView(ViewFamily);
	View.FinalPostProcessSettings.BloomDirtMask = Texture.Get();

	FSceneRenderBuilder SceneRenderBuilder(Scene);
	FViewFamilyRenderInputs* RenderInputs = SceneRenderBuilder.CreateRenderInputs(&ViewFamily);

	// Releases the resource the inputs saw when they were created.
	Texture->UpdateResource();
	const FTexture* CurrentResource = Texture->GetResource();

	std::atomic<const FTexture*> RenderedResource = nullptr;
	SceneRenderBuilder.AddRenderer(RenderInputs, [&RenderedResource](FRDGBuilder&, const FSceneRenderFunctionInputs& Inputs)
	{
		RenderedResource = Inputs.Renderer->Views[0].GetPostProcessRenderInputs().BloomDirtMask;
		return true;
	});
	SceneRenderBuilder.Execute();
	FlushRenderingCommands();

	TestTrue(TEXT("The renderer uses the texture's current resource"), RenderedResource.load() == CurrentResource);
	return true;
}

/** A film grain texture, chosen when the render inputs are created, whose resource is replaced afterwards renders with the new resource. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewFamilyRenderInputsReplacedTextureTest, "System.Renderer.ViewFamilyRenderInputs.ReplacedTextureResource", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FViewFamilyRenderInputsReplacedTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::ViewFamilyRenderInputsTests;

	FScene* Scene = GetTestScene(*this);
	if (!Scene)
	{
		return false;
	}

	if (!SupportsFilmGrain(Scene->GetShaderPlatform()))
	{
		AddInfo(TEXT("Film grain is not supported on this platform, skipping"));
		return true;
	}

	static const IConsoleVariable* FilmGrainCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.FilmGrain"));
	if (FilmGrainCVar && FilmGrainCVar->GetInt() == 0)
	{
		AddInfo(TEXT("Film grain is disabled by r.FilmGrain, skipping"));
		return true;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(CreateRenderTarget());

	TStrongObjectPtr<UTexture2D> Texture(UTexture2D::CreateTransient(4, 4));
	Texture->UpdateResource();
	FlushRenderingCommands();

	FSceneViewFamilyContext ViewFamily(MakeFamilyValues(*RenderTarget, *Scene));
	ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));
	ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetGrain(true);

	FSceneView& View = AddView(ViewFamily);
	View.FinalPostProcessSettings.FilmGrainIntensity = 1.0f;
	View.FinalPostProcessSettings.FilmGrainTexture = Texture.Get();

	FSceneRenderBuilder SceneRenderBuilder(Scene);
	FViewFamilyRenderInputs* RenderInputs = SceneRenderBuilder.CreateRenderInputs(&ViewFamily);

	// Releases the resource the inputs saw when they were created.
	Texture->UpdateResource();
	const FTexture2DResource* CurrentResource = Texture->GetResource()->GetTexture2DResource();

	std::atomic<const FTexture2DResource*> RenderedResource = nullptr;
	SceneRenderBuilder.AddRenderer(RenderInputs, [&RenderedResource](FRDGBuilder&, const FSceneRenderFunctionInputs& Inputs)
	{
		RenderedResource = Inputs.Renderer->Views[0].FilmGrainTexture;
		return true;
	});
	SceneRenderBuilder.Execute();
	FlushRenderingCommands();

	TestTrue(TEXT("The renderer uses the texture's current resource"), RenderedResource.load() == CurrentResource);
	return true;
}

/** An FX system the scene releases after its view family's render inputs are created is not passed to the renderer. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewFamilyRenderInputsReleasedFXSystemTest, "System.Renderer.ViewFamilyRenderInputs.ReleasedFXSystem", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FViewFamilyRenderInputsReleasedFXSystemTest::RunTest(const FString& Parameters)
{
	using namespace UE::ViewFamilyRenderInputsTests;

	FScene* Scene = GetTestScene(*this);
	if (!Scene)
	{
		return false;
	}

	FFXSystemInterface* FXSystem = Scene->FXSystem;
	if (!FXSystem)
	{
		AddInfo(TEXT("The scene has no FX system, skipping"));
		return true;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(CreateRenderTarget());

	FSceneViewFamilyContext ViewFamily(MakeFamilyValues(*RenderTarget, *Scene));
	ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));
	AddView(ViewFamily);

	FSceneRenderBuilder SceneRenderBuilder(Scene);
	FViewFamilyRenderInputs* RenderInputs = SceneRenderBuilder.CreateRenderInputs(&ViewFamily);

	// Stands in for world cleanup releasing the scene's FX system. Restored once the builder's render commands have run.
	FlushRenderingCommands();
	Scene->FXSystem = nullptr;

	// The renderer copies the inputs' FX system when it is constructed, before the render function runs.
	std::atomic<FFXSystemInterface*> RenderedFXSystem = FXSystem;
	SceneRenderBuilder.AddRenderer(RenderInputs, [&RenderedFXSystem](FRDGBuilder&, const FSceneRenderFunctionInputs& Inputs)
	{
		RenderedFXSystem = Inputs.Renderer->GetFXSystem();
		return true;
	});
	SceneRenderBuilder.Execute();
	FlushRenderingCommands();

	Scene->FXSystem = FXSystem;

	TestTrue(TEXT("The renderer does not use the released FX system"), RenderedFXSystem.load() == nullptr);
	return true;
}

/** A planar reflection whose own show flags would conflict with its parent's still renders in the parent's builder, which the parent can then join. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewFamilyRenderInputsPlanarReflectionShowFlagsTest, "System.Renderer.ViewFamilyRenderInputs.PlanarReflectionShowFlags", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)

bool FViewFamilyRenderInputsPlanarReflectionShowFlagsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ViewFamilyRenderInputsTests;

	FScene* Scene = GetTestScene(*this);
	if (!Scene)
	{
		return false;
	}

	UWorld* World = AutomationCommon::GetAnyGameWorld();
	TStrongObjectPtr<UPlanarReflectionComponent> Reflection(NewObject<UPlanarReflectionComponent>(World));
	Reflection->RegisterComponentWithWorld(World);
	FlushRenderingCommands();

	// Set after registering, which resets the show flags from the component's settings.
	Reflection->ShowFlags.AsMutable<FLightingShowFlags>().SetPathTracing(true);

	if (!Scene->GetExtension<FReflectionEnvironmentSceneExtension>().GetPlanarReflections_GameThread().Contains(Reflection.Get()))
	{
		AddError(TEXT("The planar reflection was not added to the scene"));
		Reflection->DestroyComponent();
		return false;
	}

	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget(CreateRenderTarget());

	FSceneViewFamilyContext ViewFamily(MakeFamilyValues(*RenderTarget, *Scene));
	ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));
	AddView(ViewFamily);

	FSceneRenderBuilder SceneRenderBuilder(Scene);
	FViewFamilyRenderInputs* RenderInputs = SceneRenderBuilder.CreateRenderInputs(&ViewFamily);
	Scene->UpdatePlanarReflectionContents(Reflection.Get(), *RenderInputs, SceneRenderBuilder);

	const bool bCompatible = SceneRenderBuilder.IsCompatible(ViewFamily.EngineShowFlags);
	if (!bCompatible)
	{
		// Adding an incompatible parent fails the builder's check, and the reflection can't render without its parent's renderer.
		RenderInputs->ViewFamily.EngineShowFlags.AsMutable<FLightingShowFlags>().SetPathTracing(true);
	}
	SceneRenderBuilder.AddRenderer(RenderInputs, &RenderNothing);
	SceneRenderBuilder.Execute();
	FlushRenderingCommands();

	Reflection->DestroyComponent();
	FlushRenderingCommands();

	TestTrue(TEXT("The parent view family is compatible with its planar reflection"), bCompatible);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
