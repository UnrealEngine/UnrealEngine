// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "SceneSystemTestUtils.h"

// Frames of the cloud scene, compared with each other and, with -FrameCaptureReference, with captures of an earlier build.
// Only the component's public API: the file also builds against the legacy cloud, whose captures are the reference.
namespace VolumetricCloudFrameCaptureTests
{

using namespace UE::Renderer::Tests;

const FName MaterialParameterName(TEXT("Cloud_GlobalDensity"));

struct FCaptureConfiguration
{
	const TCHAR* Name;
	/** One entry per cloud, added in this order in successive frames; empty for the control, which has no cloud. */
	TArray<TFunction<void(UVolumetricCloudComponent&)>> Clouds;
	/** Applied to the last cloud after the renderer has it. */
	TFunction<void(UVolumetricCloudComponent&)> UpdateAfterAdd;
	/** A sky light captures the scene in real time, and the view looks down at the floor, so that only the capture tells the clouds apart. */
	bool bRealTimeSkyCapture = false;
	/** Applied to a height fog spawned before the clouds; without it there is no fog. */
	TFunction<void(UExponentialHeightFogComponent&)> HeightFog;
	/** Applied to the sun. */
	TFunction<void(UDirectionalLightComponent&)> Sun;
};

/** A ground plane under a sky atmosphere lit by a low sun, seen from the ground looking up at the cloud layer. Each call builds its own world. */
FCapturedFrame CaptureConfiguration(FAutomationTestBase& Test, const FCaptureConfiguration& Configuration)
{
	FSceneSystemTestWorld World(Test);
	if (!World.IsValid())
	{
		return FCapturedFrame();
	}
	World.SpawnFloor(200000.0);
	World.GetWorld()->SpawnActor<ASkyAtmosphere>();
	World.SpawnDirectionalLight(FRotator(-20.0, 30.0, 0.0), 10.0f);
	if (Configuration.Sun)
	{
		for (TActorIterator<ADirectionalLight> It(World.GetWorld()); It; ++It)
		{
			UDirectionalLightComponent* Sun = CastChecked<UDirectionalLightComponent>(It->GetLightComponent());
			Configuration.Sun(*Sun);
			Sun->MarkRenderStateDirty();
		}
	}
	if (Configuration.bRealTimeSkyCapture)
	{
		ASkyLight* SkyLight = World.GetWorld()->SpawnActor<ASkyLight>();
		if (!Test.TestNotNull(TEXT("The sky light spawns"), SkyLight))
		{
			return FCapturedFrame();
		}
		SkyLight->GetLightComponent()->SetIntensity(8.0f);
		SkyLight->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		SkyLight->GetLightComponent()->SetRealTimeCaptureEnabled(true);
	}
	if (Configuration.HeightFog)
	{
		AExponentialHeightFog* Fog = World.GetWorld()->SpawnActor<AExponentialHeightFog>();
		if (!Test.TestNotNull(TEXT("The fog actor spawns"), Fog))
		{
			return FCapturedFrame();
		}
		Configuration.HeightFog(*Fog->GetComponent());
		Fog->GetComponent()->MarkRenderStateDirty();
	}
	UVolumetricCloudComponent* Cloud = nullptr;
	for (const TFunction<void(UVolumetricCloudComponent&)>& Configure : Configuration.Clouds)
	{
		AVolumetricCloud* Actor = World.GetWorld()->SpawnActor<AVolumetricCloud>();
		Cloud = Actor ? Cast<UVolumetricCloudComponent>(Actor->GetRootComponent()) : nullptr;
		if (!Test.TestNotNull(TEXT("The cloud actor spawns"), Cloud))
		{
			return FCapturedFrame();
		}
		Configure(*Cloud);
		World.UpdateScene();
	}
	if (Cloud && Configuration.UpdateAfterAdd)
	{
		Configuration.UpdateAfterAdd(*Cloud);
	}

	FFrameCaptureSettings Settings;
	Settings.ViewLocation = FVector(0.0, 0.0, 200.0);
	Settings.ViewRotation = FRotator(Configuration.bRealTimeSkyCapture ? -60.0 : 15.0, 0.0, 0.0);
	Settings.bGlobalIlluminationShowFlag = Configuration.bRealTimeSkyCapture;
	FSceneFrameCapture Capture(World, Settings);
	// Off at the lowest scalability level.
	Capture.PinCVar(TEXT("r.VolumetricCloud"), 1);
	if (Configuration.bRealTimeSkyCapture)
	{
		// Every frame captures all faces, so the capture does not depend on how many frames the slices had.
		Capture.PinCVar(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice"), 0);
	}
	return Capture.Capture();
}

} // namespace VolumetricCloudFrameCaptureTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVolumetricCloudFrameCaptureTest, "System.Renderer.VolumetricCloud.FrameCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FVolumetricCloudFrameCaptureTest::RunTest(const FString& Parameters)
{
	using namespace VolumetricCloudFrameCaptureTests;
	if (!CanRunSceneSystemTests(*this))
	{
		return true;
	}

	const TFunction<void(UVolumetricCloudComponent&)> DefaultLayer = [](UVolumetricCloudComponent&) {};
	const TFunction<void(UVolumetricCloudComponent&)> LowLayer = [](UVolumetricCloudComponent& Cloud)
	{
		Cloud.SetLayerBottomAltitude(1.0f);
		Cloud.SetLayerHeight(2.0f);
	};
	const TFunction<void(UVolumetricCloudComponent&)> HiddenInSkyCaptures = [](UVolumetricCloudComponent& Cloud) { Cloud.SetVisibleInRealTimeSkyCaptures(false); };
	const TFunction<void(UVolumetricCloudComponent&)> DimMaterial = [](UVolumetricCloudComponent& Cloud)
	{
		UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Cloud.GetMaterial(), &Cloud);
		float Value = 0.0f;
		Instance->GetScalarParameterValue(MaterialParameterName, Value);
		Instance->SetScalarParameterValue(MaterialParameterName, Value * 0.25f);
		Cloud.SetMaterial(Instance);
	};
	const TArray<FCaptureConfiguration> Configurations =
	{
		{ TEXT("CloudOff"), {} },
		{ TEXT("Default"), { DefaultLayer } },
		{ TEXT("LayerAltitude"), { LowLayer } },
		{ TEXT("MaterialParameter"), { DimMaterial } },
		{ TEXT("TwoClouds"), { LowLayer, DefaultLayer } },
		{ TEXT("Moved"), { DefaultLayer }, [](UVolumetricCloudComponent& Cloud) { Cloud.SetWorldLocation(FVector(50000.0, 0.0, 100000.0)); } },
		{ TEXT("ChangedAfterAdd"), { DefaultLayer }, LowLayer },
		{ TEXT("MaterialChangedAfterAdd"), { DefaultLayer }, DimMaterial },
		{ TEXT("SkyCaptureControl"), {}, {}, true },
		{ TEXT("SkyCapture"), { DefaultLayer }, {}, true },
		{ TEXT("SkyCaptureCloudHidden"), { HiddenInSkyCaptures }, {}, true },
		{ TEXT("SkyCaptureCloudShadow"), { HiddenInSkyCaptures }, {}, true, {}, [](UDirectionalLightComponent& Sun)
			{
				Sun.bCastCloudShadows = true;
				Sun.CloudShadowOnAtmosphereStrength = 2.0f;
				Sun.CloudShadowOnSurfaceStrength = 0.0f;
			} },
		{ TEXT("FogVisible"), { DefaultLayer }, {}, false, [](UExponentialHeightFogComponent&) {} },
	};
	enum EIndex : int32 { Control, Default, LayerAltitude, MaterialParameter, TwoClouds, Moved, ChangedAfterAdd, MaterialChangedAfterAdd,
		SkyCaptureControl, SkyCapture, SkyCaptureCloudHidden, SkyCaptureCloudShadow, FogVisible, Num };
	UTEST_EQUAL(TEXT("Every configuration has an index"), Configurations.Num(), int32(Num));

	FFrameCaptureSession Session(*this, TEXT("VolumetricCloud"));
	TArray<FCapturedFrame> FirstTakes;
	for (const FCaptureConfiguration& Configuration : Configurations)
	{
		// The second take is independent of the first, as a capture in a later session is.
		FirstTakes.Add(CaptureConfiguration(*this, Configuration));
		const FCapturedFrame SecondTake = CaptureConfiguration(*this, Configuration);
		Session.Save(Configuration.Name, TEXT("A"), FirstTakes.Last());
		Session.Save(Configuration.Name, TEXT("B"), SecondTake);
		FFrameDifference Noise;
		if (CompareFrames(*this, FirstTakes.Last(), SecondTake, Noise))
		{
			Session.AddNoiseSample(Configuration.Name, Noise);
		}
	}

	constexpr float MinMeanDifference = 1.0f;
	const auto ExpectDifferent = [&](const int32 Index, const int32 Other)
	{
		FFrameDifference Difference;
		if (CompareFrames(*this, FirstTakes[Index], FirstTakes[Other], Difference))
		{
			Session.ExpectDifferent(Configurations[Index].Name, Configurations[Other].Name, Difference, MinMeanDifference);
		}
	};
	const auto ExpectSame = [&](const int32 Index, const int32 Other)
	{
		FFrameDifference Difference;
		if (CompareFrames(*this, FirstTakes[Index], FirstTakes[Other], Difference))
		{
			Session.ExpectWithinNoise(Configurations[Index].Name, Configurations[Other].Name, Difference);
		}
	};

	// A capture that silently renders no cloud matches the control, and a setting the renderer drops matches the default cloud.
	for (const int32 Index : { Default, LayerAltitude, MaterialParameter, TwoClouds, Moved, ChangedAfterAdd, MaterialChangedAfterAdd })
	{
		ExpectDifferent(Index, Control);
	}
	for (const int32 Index : { LayerAltitude, MaterialParameter, FogVisible })
	{
		ExpectDifferent(Index, Default);
	}
	// Of two clouds only the last added renders, and the cloud layer does not follow the component.
	ExpectDifferent(TwoClouds, LayerAltitude);
	ExpectSame(TwoClouds, Default);
	ExpectSame(Moved, Default);
	// A cloud changed after the renderer has it renders as one added with the change.
	ExpectSame(ChangedAfterAdd, LayerAltitude);
	ExpectSame(MaterialChangedAfterAdd, MaterialParameter);
	// The real time sky capture sees the cloud unless the cloud is hidden from it, and its sky gets the shadow of a hidden cloud.
	ExpectDifferent(SkyCapture, SkyCaptureControl);
	ExpectSame(SkyCaptureCloudHidden, SkyCaptureControl);
	ExpectDifferent(SkyCaptureCloudShadow, SkyCaptureCloudHidden);

	for (int32 Index = 0; Index < Configurations.Num(); ++Index)
	{
		Session.CompareWithReference(Configurations[Index].Name, FirstTakes[Index]);
	}
	Session.Finish();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
