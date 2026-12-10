// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/Viewport.h"
#include "Misc/AutomationTest.h"
#include "ShowFlags.h"
#include "ShowFlags/DebugShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::ViewportTests
{
	/** Gives the tests access to the protected stored show flags of UViewport. */
	struct FViewportAccess : public UViewport
	{
		static const FEngineShowFlags& GetShowFlags(const UViewport& Viewport)
		{
			return Viewport.*(&FViewportAccess::ShowFlags);
		}
	};
}

// SetShowFlag, SetLightIntensity and SetSkyIntensity do not need the Slate viewport, and the show flag is stored for when it is built.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewportSettersWithoutSlateWidgetTest,
		"System.Engine.UMG.Components.Viewport.SettersWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FViewportSettersWithoutSlateWidgetTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UViewport> Viewport(NewObject<UViewport>(GetTransientPackage()));
	Viewport->SetShowFlag(TEXT("Bounds"), true);
	Viewport->SetLightIntensity(2.0f);
	Viewport->SetSkyIntensity(2.0f);

	const FEngineShowFlags& ShowFlags = UE::UMG::Private::ViewportTests::FViewportAccess::GetShowFlags(*Viewport);
	TestTrue(TEXT("The show flag is stored for when the Slate viewport is built"), ShowFlags.As<FDebugShowFlags>().Bounds != 0);
	return true;
}

// SetEnableAdvancedFeatures stores the requested state when the Slate viewport does not exist.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewportEnableAdvancedFeaturesWithoutSlateWidgetTest,
		"System.Engine.UMG.Components.Viewport.EnableAdvancedFeaturesWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FViewportEnableAdvancedFeaturesWithoutSlateWidgetTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UViewport> Viewport(NewObject<UViewport>(GetTransientPackage()));
	const FEngineShowFlags& ShowFlags = UE::UMG::Private::ViewportTests::FViewportAccess::GetShowFlags(*Viewport);

	Viewport->SetEnableAdvancedFeatures(true);
	TestTrue(TEXT("Advanced features (TemporalAA) are enabled in the stored flags"), ShowFlags.As<FPostProcessShowFlags>().TemporalAA != 0);

	Viewport->SetEnableAdvancedFeatures(false);
	TestTrue(TEXT("Advanced features (TemporalAA) are disabled in the stored flags"), ShowFlags.As<FPostProcessShowFlags>().TemporalAA == 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
