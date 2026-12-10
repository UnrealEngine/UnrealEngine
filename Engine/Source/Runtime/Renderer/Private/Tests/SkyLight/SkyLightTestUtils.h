// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Math/Color.h"
#include "Math/SHMath.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"
#include "Containers/Map.h"
#include "Engine/EngineTypes.h"
#include "SceneViewStateReference.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class ASkyLight;
class FAutomationTestBase;
class FScene;
class UTextureCube;
class UTextureRenderTarget2D;
class USkyLightComponent;
class UWorld;

#define IMPLEMENT_SKYLIGHT_TEST(TestClass, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(TestClass, "System.Renderer.SkyLight." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

namespace UE::Renderer::Private::SkyLightTests
{

/** Values of FRealTimeSlicedReflectionCapture::EFirstFrameState. */
inline constexpr int32 FirstFrameInit = 0;
inline constexpr int32 FirstFrameFirst = 1;
inline constexpr int32 FirstFrameBeyond = 2;

/** What the renderer holds for the active sky light. Test-owned, so tests do not depend on the renderer's representation. */
struct FSkyLightSnapshot
{
	float BlendFraction = 0.0f;
	float SkyDistanceThreshold = 0.0f;
	const void* BlendDestinationTexture = nullptr;
	bool bCastShadows = false;
	bool bWantsStaticShadowing = false;
	bool bHasStaticLighting = false;
	bool bCastVolumetricShadow = false;
	int32 CastRayTracedShadow = 0;
	bool bAffectReflection = false;
	bool bAffectGlobalIllumination = false;
	bool bTransmission = false;
	int32 OcclusionCombineMode = 0;
	float AverageBrightness = 0.0f;
	float IndirectLightingIntensity = 0.0f;
	float VolumetricScatteringIntensity = 0.0f;
	FSHVectorRGB3 IrradianceEnvironmentMap;
	float OcclusionMaxDistance = 0.0f;
	float Contrast = 0.0f;
	float OcclusionExponent = 0.0f;
	float MinOcclusion = 0.0f;
	FLinearColor OcclusionTint = FLinearColor::Black;
	bool bCloudAmbientOcclusion = false;
	float CloudAmbientOcclusionExtent = 0.0f;
	float CloudAmbientOcclusionStrength = 0.0f;
	float CloudAmbientOcclusionMapResolutionScale = 0.0f;
	float CloudAmbientOcclusionApertureScale = 0.0f;
	bool bRealTimeCaptureEnabled = false;
	FVector CapturePosition = FVector::ZeroVector;
	uint32 CaptureCubeMapResolution = 0;
	FLinearColor LowerHemisphereColor = FLinearColor::Black;
	bool bLowerHemisphereIsSolidColor = false;
	FLinearColor SpecifiedCubemapColorScale = FLinearColor::Black;
};

/** Render thread sky light state of one scene, copied on the render thread after a flush. */
struct FSkyLightRenderState
{
	/** Default-initialized when the scene has no sky light. */
	FSkyLightSnapshot Light;
	bool bHasLight = false;
	/** Resolved from the per-light tag the test world writes into SamplesPerPixel. */
	const USkyLightComponent* ActiveComponent = nullptr;
	/** Changes when the renderer gets a new object for the light: its entity's serial, as a freed proxy's address can be reused. */
	uint64 ProxyId = 0;
	FLinearColor EffectiveColor = FLinearColor::Black;
	bool bMovable = false;
	/** Editor only. */
	float SecondsToNextIncompleteCapture = 0.0f;

	const void* Texture = nullptr;
	uint32 TextureSize = 0;
	uint32 TextureNumMips = 0;

	int32 FirstFrameState = FirstFrameInit;
	int32 SliceState = -1;
	int32 SliceSubStep = 0;
	int32 ReadyIndex = -1;
	bool bCanSample = false;
	/** Width of convolved target 0. */
	uint32 ConvolvedTargetSize = 0;

	bool bCachedShouldRenderSkylightInBasePass = false;
	bool bCachedSkyLightRealTimeCapture = false;
	uint32 PathTracingInvalidationCounter = 0;
	bool bLumenSupported = false;
	bool bLumenSkyLightValid = false;
	FLinearColor LumenSkyLightColor = FLinearColor::Black;
	uint32 FrameNumberRenderThread = 0;

	bool HasLight() const
	{
		return bHasLight;
	}
};

/** Pins the sky light cvars these tests depend on to their engine default for the scope, so project config does not change expected values. */
class FSkyLightCVarScope
{
public:
	FSkyLightCVarScope();
	~FSkyLightCVarScope();

	void Set(const TCHAR* Name, int32 Value);
	void Set(const TCHAR* Name, float Value);

private:
	struct FOverride
	{
		IConsoleVariable* CVar = nullptr;
		FString OriginalValue;
		EConsoleVariableFlags OriginalSetBy = ECVF_SetByConstructor;
	};

	void SetString(const TCHAR* Name, const FString& Value);

	TArray<FOverride> Overrides;
};

struct FRenderFrameOptions
{
	bool bSkyLighting = true;
	bool bAtmosphere = true;
	bool bLumen = false;
};

/** Transient EditorPreview world with its own scene, driven by hand. */
class FSkyLightTestWorld
{
public:
	/** In the editor, -SkyLightTestsES31 on the command line gives the world a mobile (ES3.1) scene: the editor itself does not start below SM5. */
	explicit FSkyLightTestWorld(FAutomationTestBase& InTest);
	~FSkyLightTestWorld();

	bool IsValid() const
	{
		return Scene != nullptr;
	}

	UWorld* GetWorld() const
	{
		return World.Get();
	}

	/** Spawns an ASkyLight, applies Configure, and marks its render state dirty. Nothing reaches the renderer before EndFrame. */
	USkyLightComponent* SpawnLight(TFunctionRef<void(USkyLightComponent&)> Configure);
	USkyLightComponent* SpawnCubemapLight(UTextureCube* Cubemap, EComponentMobility::Type Mobility = EComponentMobility::Movable);
	/** Gray cubemap light, captured and visible to the renderer. */
	USkyLightComponent* SpawnCapturedLight(int32 GrayIndex = 1);
	USkyLightComponent* SpawnRealTimeLight();
	void DestroyLight(USkyLightComponent* Light);

	/** Sky atmosphere and its sun, so a real time capture has content. */
	void SpawnSky();
	void RotateSun(const FRotator& Rotation);
	/** Unit sphere at the origin, in front of the RenderFrame camera. */
	void SpawnSphere();

#if WITH_EDITOR
	/** The PIE purge of the editor world's scene, with r.PurgeEditorSceneDuringPIE on: a scene without a renderer until RestoreScene. Only the game thread calls are usable in between. */
	void PurgeScene();
	void RestoreScene();
#endif

	/** Applies deferred render state recreates and transform updates. */
	void EndFrame();
	/** One scene update, then a flush. */
	void UpdateScene() const;
	void PumpScene();
	/** Runs the game thread capture queue for this world, then EndFrame. */
	void TickCaptures(bool bFlush = true);
	void CaptureAndPump();
	/** Renders one 64x64 frame of the scene. Call once per engine frame: time slicing is keyed on the render thread frame number. */
	void RenderFrame(const FRenderFrameOptions& Options = FRenderFrameOptions());

	/** The render thread's state, after a scene update unless bUpdateScene is false. */
	FSkyLightRenderState ReadState(bool bUpdateScene = true) const;
	/** Packed SH buffer read by View.SkyIrradianceEnvironmentMap; empty before the first RenderFrame. */
	TArray<FVector4f> ReadSkyIrradianceBuffer() const;
	/** Mean linear color of the center of the last RenderFrame. */
	FLinearColor ReadCenterColor() const;

	void CollectGarbage();

private:
	FAutomationTestBase& Test;
	TStrongObjectPtr<UWorld> World;
	TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
	FSceneViewStateReference ViewState;
	FScene* Scene = nullptr;
	TWeakObjectPtr<AActor> Sun;
	/** SamplesPerPixel tag -> light. Compared, never dereferenced. */
	TMap<int32, const USkyLightComponent*> LightsByTag;
	int32 NextLightTag = 1000;
};

/** Expected time slicing state after each rendered frame, for FrameInterval 1. Mirrors FReflectionEnvironmentSceneExtension::FRenderer::CaptureSkyEnvMap. */
struct FSliceModel
{
	int32 FirstFrameState = FirstFrameInit;
	int32 State = -1;
	int32 SubStep = 0;
	int32 ReadyIndex = -1;
	/** Number of ready index flips since the last reset. */
	int32 NumFlips = 0;

	/** A new sky light proxy was set. The ready index survives. */
	void Reset();
	void RenderFrame(int32 FacesPerFrame);
	bool Matches(const FSkyLightRenderState& RenderState) const;
	FString ToString() const;
};

FString SliceToString(const FSkyLightRenderState& RenderState);

/** State of a test that runs one step per engine frame. Step returns true when the test is over. */
struct FFrameTest
{
	explicit FFrameTest(FAutomationTestBase& InTest)
		: Test(InTest)
		, World(InTest)
	{
	}

	/** RenderFrame, plus a check that the render thread frame number moved since the previous one. */
	FSkyLightRenderState RenderAndRead(const FRenderFrameOptions& Options = FRenderFrameOptions());

	FAutomationTestBase& Test;
	FSkyLightCVarScope CVars;
	FSkyLightTestWorld World;
	TFunction<bool(FFrameTest&)> Step;
	int32 Frame = 0;
	uint32 LastRenderedFrameNumber = MAX_uint32;
};

/** Queues Step to run once per engine frame until it returns true. */
void RunFrameTest(FAutomationTestBase& Test, TFunction<bool(FFrameTest&)> Step);

bool CanRunRenderTests(FAutomationTestBase& Test);

/** Engine gray cubemaps, compiled. Index 0 dark, 1 mid, 2 light. */
UTextureCube* LoadGrayCubemap(int32 Index);
/** Transient cubemap with a different color per face. */
UTextureCube* CreateFaceColorCubemap();
/** Transient FP32 cubemap, every texel (Value, Value, Value). */
UTextureCube* CreateFloat32Cubemap(float Value);

/** One check per member of the light's render data; texture and proxy addresses are not compared. */
void TestSameRenderData(FAutomationTestBase& Test, const FString& What, const FSkyLightRenderState& Actual, const FSkyLightRenderState& Expected);

/** Packed buffer contents FReflectionEnvironmentSceneExtension::FRenderer::UpdateSkyIrradianceBuffer uploads for the given capture values. */
TArray<FVector4f> PackSkyIrradiance(const FSHVectorRGB3& Irradiance, float AverageBrightness);
/** Buffer contents with no sky light. */
TArray<FVector4f> MakeZeroSkyIrradiance();

bool IsNearlyEqual(const FSHVectorRGB3& A, const FSHVectorRGB3& B, float Tolerance = 1.e-4f);
bool IsNearlyEqual(const TArray<FVector4f>& A, const TArray<FVector4f>& B, float Tolerance = 1.e-3f);
float GetLuminance(const FSHVectorRGB3& Irradiance);

} // namespace UE::Renderer::Private::SkyLightTests

#endif // WITH_DEV_AUTOMATION_TESTS
