// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CapsuleShadowRendering.h"
#include "DistanceField/DistanceFieldSceneExtension.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "Tests/AutomationCommon.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

namespace UE::SceneSettingsTests
{
	struct FSceneSettings
	{
		float DefaultMaxDistanceFieldOcclusionDistance = 0.0f;
		float GlobalDistanceFieldViewDistance = 0.0f;
		float DynamicIndirectShadowsSelfShadowingIntensity = 0.0f;

		bool operator==(const FSceneSettings& Other) const
		{
			return DefaultMaxDistanceFieldOcclusionDistance == Other.DefaultMaxDistanceFieldOcclusionDistance
				&& GlobalDistanceFieldViewDistance == Other.GlobalDistanceFieldViewDistance
				&& DynamicIndirectShadowsSelfShadowingIntensity == Other.DynamicIndirectShadowsSelfShadowingIntensity;
		}
	};

	/** The values the scene is expected to use for the given world settings. */
	FSceneSettings GetExpectedSettings(const AWorldSettings& WorldSettings)
	{
		FSceneSettings Settings;
		Settings.DefaultMaxDistanceFieldOcclusionDistance = WorldSettings.DefaultMaxDistanceFieldOcclusionDistance;
		Settings.GlobalDistanceFieldViewDistance = WorldSettings.GlobalDistanceFieldViewDistance;
		Settings.DynamicIndirectShadowsSelfShadowingIntensity = FMath::Clamp(WorldSettings.DynamicIndirectShadowsSelfShadowingIntensity, 0.0f, 1.0f);
		return Settings;
	}

	/** The values the scene's render thread readers see. */
	FSceneSettings ReadSceneSettings(const FScene& Scene)
	{
		FSceneSettings Settings;
		const FScene* ScenePtr = &Scene;
		ENQUEUE_RENDER_COMMAND(ReadSceneSettings)(
			[ScenePtr, &Settings](FRHICommandListBase&)
		{
			const FDistanceFieldSceneExtension& DistanceFieldExtension = ScenePtr->GetExtension<FDistanceFieldSceneExtension>();
			Settings.DefaultMaxDistanceFieldOcclusionDistance = DistanceFieldExtension.GetDefaultMaxDistanceFieldOcclusionDistance();
			Settings.GlobalDistanceFieldViewDistance = DistanceFieldExtension.GetGlobalDistanceFieldViewDistance();
			Settings.DynamicIndirectShadowsSelfShadowingIntensity = ScenePtr->GetExtension<FCapsuleShadowSceneExtension>().GetDynamicIndirectShadowsSelfShadowingIntensity();
		});
		FlushRenderingCommands();
		return Settings;
	}

	void SetWorldSettings(AWorldSettings& WorldSettings, const FSceneSettings& Settings)
	{
		WorldSettings.DefaultMaxDistanceFieldOcclusionDistance = Settings.DefaultMaxDistanceFieldOcclusionDistance;
		WorldSettings.GlobalDistanceFieldViewDistance = Settings.GlobalDistanceFieldViewDistance;
		WorldSettings.DynamicIndirectShadowsSelfShadowingIntensity = Settings.DynamicIndirectShadowsSelfShadowingIntensity;
	}
}

/**
 * The scene picks up the world settings it was created with, and edited world settings reach the render thread
 * through FSceneInterface::UpdateSceneSettings.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneSettingsFollowWorldSettingsTest, "System.Renderer.SceneSettings.FollowWorldSettings", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI)
bool FSceneSettingsFollowWorldSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneSettingsTests;

	UWorld* World = AutomationCommon::GetAnyGameWorld();
	FScene* Scene = World && World->Scene ? World->Scene->GetRenderScene() : nullptr;
	AWorldSettings* WorldSettings = World ? World->GetWorldSettings() : nullptr;
	if (!Scene || !WorldSettings)
	{
		AddError(TEXT("Needs a game world with a scene and world settings, run with -game"));
		return false;
	}

	const FSceneSettings Original = GetExpectedSettings(*WorldSettings);
	const FSceneSettings OriginalRaw = { WorldSettings->DefaultMaxDistanceFieldOcclusionDistance, WorldSettings->GlobalDistanceFieldViewDistance, WorldSettings->DynamicIndirectShadowsSelfShadowingIntensity };
	const FSceneSettings AtCreation = ReadSceneSettings(*Scene);

	// Out of range intensity checks the clamp; the distances only need to differ from the current ones.
	const FSceneSettings Edited = { Original.DefaultMaxDistanceFieldOcclusionDistance + 123.0f, Original.GlobalDistanceFieldViewDistance + 456.0f, 2.0f };
	SetWorldSettings(*WorldSettings, Edited);
	Scene->UpdateSceneSettings(WorldSettings);
	const FSceneSettings AfterUpdate = ReadSceneSettings(*Scene);
	const FSceneSettings ExpectedAfterUpdate = GetExpectedSettings(*WorldSettings);

	SetWorldSettings(*WorldSettings, OriginalRaw);
	Scene->UpdateSceneSettings(WorldSettings);
	const FSceneSettings AfterRestore = ReadSceneSettings(*Scene);

	TestTrue(TEXT("The scene starts with the world settings it was created with"), AtCreation == Original);
	TestTrue(TEXT("Edited world settings reach the render thread"), AfterUpdate == ExpectedAfterUpdate);
	TestEqual(TEXT("The self-shadowing intensity is clamped"), AfterUpdate.DynamicIndirectShadowsSelfShadowingIntensity, 1.0f);
	TestTrue(TEXT("The settings are restored"), AfterRestore == Original);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
