// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Slate/UIScalePolicy.h"

#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Misc/AutomationTest.h"
#include "Slate/SceneViewport.h"
#include "Slate/SGameLayerManager.h"
#include "UObject/Package.h"
#include "UnrealClient.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UIScalePolicy)

namespace UE::UIScaling
{
	float GetScalePolicyMultiplier(EUIScalePolicy Policy, const UGameViewportClient* ViewportClient)
	{
		if (Policy == EUIScalePolicy::Inherit || ViewportClient == nullptr)
		{
			return 1.0f;
		}

		const FSceneViewport* Viewport = ViewportClient->Viewport;
		if (Viewport == nullptr)
		{
			return 1.0f;
		}

		const FIntPoint ViewportSize = Viewport->GetSizeXY();
		const UUserInterfaceSettings* UserInterfaceSettings = GetDefault<UUserInterfaceSettings>();

		// The scale the subtree is already nested inside. Dividing the desired scale by it leaves precisely the
		// correction a nested scaler must contribute, so the two multiply back to the desired scale exactly.
		float ViewportUIScale = 0.0f;
		if (const TSharedPtr<SGameLayerManager> GameLayerManager = StaticCastSharedPtr<SGameLayerManager>(ViewportClient->GetGameLayerManager()))
		{
			ViewportUIScale = GameLayerManager->GetGameViewportUIScale();
		}

		// Before the layer manager exists, the value it would report comes from the same settings query it uses.
		if (ViewportUIScale <= 0.0f)
		{
			ViewportUIScale = UserInterfaceSettings->GetDPIScaleBasedOnSize(ViewportSize);
		}
		ViewportUIScale = FMath::Max(ViewportUIScale, 0.01f);

		float DesiredScale = ViewportUIScale;
		switch (Policy)
		{
		case EUIScalePolicy::ClampMinToOne:
			DesiredScale = FMath::Max(ViewportUIScale, 1.0f);
			break;

		case EUIScalePolicy::PhysicalDensity:
			if (!UserInterfaceSettings->GetPhysicalDensityScale(ViewportSize, DesiredScale))
			{
				return 1.0f;
			}
			break;

		case EUIScalePolicy::ScreenFraction:
			DesiredScale = UserInterfaceSettings->GetDesignScreenFitScale(ViewportSize);
			break;

		default:
			return 1.0f;
		}

		return DesiredScale / ViewportUIScale;
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDesignScreenFitScaleTest, "System.Engine.UI.DesignScreenFitScale",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FDesignScreenFitScaleTest::RunTest(const FString& Parameters)
{
	UUserInterfaceSettings* Settings = NewObject<UUserInterfaceSettings>(GetTransientPackage());
	constexpr float Tolerance = 1e-3f;

	struct FCase
	{
		const TCHAR* Description;
		FIntPoint Viewport;
		float Expected;
	};

	const FCase Cases[] =
	{
		{ TEXT("16:9 landscape at the design size"), FIntPoint(1920, 1080), 1.0f },
		{ TEXT("16:9 portrait matches its landscape twin"), FIntPoint(1080, 1920), 1.0f },
		{ TEXT("20:9 landscape is limited by the short side"), FIntPoint(2400, 1080), 1.0f },
		{ TEXT("20:9 portrait matches its landscape twin"), FIntPoint(1080, 2400), 1.0f },
		{ TEXT("4:3 landscape is limited by the long side"), FIntPoint(1440, 1080), 0.75f },
		{ TEXT("4:3 portrait matches its landscape twin"), FIntPoint(1080, 1440), 0.75f },
		{ TEXT("21:9 ultrawide follows the short side"), FIntPoint(3440, 1440), 1440.0f / 1080.0f },
		{ TEXT("Square viewport"), FIntPoint(1500, 1500), 1500.0f / 1920.0f },
		{ TEXT("Degenerate viewport inherits"), FIntPoint(0, 1080), 1.0f },
	};

	// The design size may be authored in either orientation; the result must not depend on which.
	const FIntPoint DesignSizes[] = { FIntPoint(1920, 1080), FIntPoint(1080, 1920) };
	for (const FIntPoint& DesignSize : DesignSizes)
	{
		Settings->DesignScreenSize = DesignSize;

		for (const FCase& Case : Cases)
		{
			TestNearlyEqual(FString::Printf(TEXT("%s (design %dx%d)"), Case.Description, Settings->DesignScreenSize.X, Settings->DesignScreenSize.Y),
				Settings->GetDesignScreenFitScale(Case.Viewport), Case.Expected, Tolerance);
		}
	}

	Settings->DesignScreenSize = FIntPoint(0, 0);
	TestNearlyEqual(TEXT("Degenerate design size inherits"), Settings->GetDesignScreenFitScale(FIntPoint(1920, 1080)), 1.0f, Tolerance);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
