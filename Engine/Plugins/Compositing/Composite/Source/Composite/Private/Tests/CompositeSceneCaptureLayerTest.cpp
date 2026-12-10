// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/ActorTestSpawner.h"
#include "Components/CompositeSceneCapture2DComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CompositeActor.h"
#include "CompositeCustomVersion.h"
#include "CompositeRenderWork.h"
#include "Engine/StaticMeshActor.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "Passes/CompositePassBase.h"
#include "SceneView.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryWriter.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "UObject/UnrealType.h"
#include "ShowFlags/PrimitiveShowFlags.h"

TEST_CLASS_WITH_FLAGS(
	FCompositeSceneCaptureLayerTests,
	"Composite.UnitTests.SceneCaptureLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	TUniquePtr<FActorTestSpawner> Spawner;
	ACompositeActor* CompositeActor = nullptr;
	AStaticMeshActor* TargetActor = nullptr;
	UCompositeLayerSceneCapture* Layer = nullptr;

	BEFORE_EACH()
	{
		Spawner = MakeUnique<FActorTestSpawner>();

		CompositeActor = &Spawner->SpawnActor<ACompositeActor>();
		TargetActor = &Spawner->SpawnActor<AStaticMeshActor>();

		Layer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
		CompositeActor->SetCompositeLayers({ Layer });
		Layer->SetIsEnabled(true);
	}

	AFTER_EACH()
	{
		Layer = nullptr;
		TargetActor = nullptr;
		CompositeActor = nullptr;
		Spawner.Reset();
	}

	TEST_METHOD(LayerDisableAndReenableRestoresPrimitiveVisibility)
	{
		Layer->SetActors({ TargetActor });
		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		Layer->SetIsEnabled(false);
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));

		Layer->SetIsEnabled(true);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(LayerAddedAfterActorsAssignedHidesPrimitives)
	{
		UCompositeLayerSceneCapture* PreConfiguredLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
		PreConfiguredLayer->SetActors({ TargetActor });

		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetCompositeLayers({ PreConfiguredLayer });
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(EditorArrayEditActivatesNewlyAddedLayer)
	{
		UCompositeLayerSceneCapture* PreConfiguredLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
		PreConfiguredLayer->SetActors({ TargetActor });

		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));

		FArrayProperty* LayersProp = FindFProperty<FArrayProperty>(ACompositeActor::StaticClass(), TEXT("CompositeLayers"));
		ASSERT_THAT(IsNotNull(LayersProp));

		CompositeActor->PreEditChange(LayersProp);
		FScriptArrayHelper ArrayHelper(LayersProp, LayersProp->ContainerPtrToValuePtr<void>(CompositeActor));
		const int32 NewIndex = ArrayHelper.AddValue();
		FObjectPropertyBase* InnerProp = CastFieldChecked<FObjectPropertyBase>(LayersProp->Inner);
		InnerProp->SetObjectPropertyValue(ArrayHelper.GetRawPtr(NewIndex), PreConfiguredLayer);

		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(LayersProp);
		PropertyChain.SetActivePropertyNode(LayersProp);
		FPropertyChangedEvent PropertyEvent(LayersProp, EPropertyChangeType::ArrayAdd);
		FPropertyChangedChainEvent ChainEvent(PropertyChain, PropertyEvent);
		CompositeActor->PostEditChangeChainProperty(ChainEvent);

		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(EditorEnabledChangesUseVirtualSetter)
	{
		Layer->SetActors({ TargetActor });
		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		FBoolProperty* EnabledProperty = FindFProperty<FBoolProperty>(Layer->GetClass(), TEXT("bIsEnabled"));
		ASSERT_THAT(IsNotNull(EnabledProperty));

		for (bool bEnabled : { false, true })
		{
			Layer->PreEditChange(EnabledProperty);
			EnabledProperty->SetPropertyValue_InContainer(Layer, bEnabled);
			FPropertyChangedEvent Event(EnabledProperty, EPropertyChangeType::ValueSet);
			Layer->PostEditChangeProperty(Event);
			ASSERT_THAT(AreEqual(bEnabled, bool(Mesh->bVisibleInSceneCaptureOnly)));
		}
	}

	TEST_METHOD(CompositeActorDisableAndReenableRestoresPrimitiveVisibility)
	{
		Layer->SetActors({ TargetActor });
		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetIsEnabled(false);
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetIsEnabled(true);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetIsActive(false);
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetIsActive(true);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(UncheckedVisibleInSceneCaptureOnlyDoesNotClobberManualPrimitiveFlag)
	{
		Layer->SetVisibleInSceneCaptureOnly(false);
		Layer->SetActors({ TargetActor });

		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		Mesh->SetVisibleInSceneCaptureOnly(true);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		Layer->SetIsEnabled(false);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetIsEnabled(false);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		CompositeActor->SetCompositeLayers({});
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(SharedActorStaysHiddenWhileAnotherActiveLayerClaimsItAndRestoresWhenAllRemoved)
	{
		UCompositeLayerSceneCapture* SecondLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
		CompositeActor->SetCompositeLayers({ Layer, SecondLayer });

		Layer->SetActors({ TargetActor });
		SecondLayer->SetActors({ TargetActor });

		UStaticMeshComponent* Mesh = TargetActor->GetStaticMeshComponent();
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		Layer->SetIsEnabled(false);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		Layer->SetIsEnabled(true);
		ASSERT_THAT(IsTrue(bool(Mesh->bVisibleInSceneCaptureOnly)));

		// Removing both layers simultaneously must restore visibility instead of cross-blocking each other.
		CompositeActor->SetCompositeLayers({});
		ASSERT_THAT(IsFalse(bool(Mesh->bVisibleInSceneCaptureOnly)));
	}

	TEST_METHOD(CaptureSettingsConfigureSceneCaptureComponent)
	{
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		// Simulate a Custom override zeroing out PostProcessBlendWeight and duplicating TemporalAA entries.
		Capture->PostProcessBlendWeight = 0.0f;
		Capture->SetShowFlagSettings({
			FEngineShowFlagsSetting{ TEXT("TemporalAA"), true },
			FEngineShowFlagsSetting{ TEXT("TemporalAA"), true },
		});

		Layer->SetSettings(ECompositeSceneCaptureSettings::Performance);
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsFalse(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(IsNear(1.0f, Capture->PostProcessBlendWeight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::None, Capture->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(AreEqual(EReflectionMethod::None, Capture->PostProcessSettings.ReflectionMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));

		Layer->SetSettings(ECompositeSceneCaptureSettings::Cinematic);
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsTrue(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(IsNear(1.0f, Capture->PostProcessBlendWeight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::Lumen, Capture->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(AreEqual(EReflectionMethod::Lumen, Capture->PostProcessSettings.ReflectionMethod.GetValue()));
		ASSERT_THAT(IsTrue(bool(Capture->PostProcessSettings.bOverride_LumenFinalGatherScreenTraces)));
		ASSERT_THAT(IsTrue(bool(Capture->PostProcessSettings.LumenFinalGatherScreenTraces)));
		ASSERT_THAT(IsTrue(bool(Capture->PostProcessSettings.bOverride_LumenReflectionsScreenTraces)));
		ASSERT_THAT(IsTrue(bool(Capture->PostProcessSettings.LumenReflectionsScreenTraces)));
		ASSERT_THAT(IsTrue(bool(Capture->PostProcessSettings.bOverride_LumenSurfaceCacheResolution)));
		ASSERT_THAT(IsNear(1.0f, Capture->PostProcessSettings.LumenSurfaceCacheResolution, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(bool(Capture->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));

		Layer->SetSettings(ECompositeSceneCaptureSettings::Default);
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsTrue(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::Lumen, Capture->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(AreEqual(EReflectionMethod::Lumen, Capture->PostProcessSettings.ReflectionMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.LumenFinalGatherScreenTraces)));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.LumenReflectionsScreenTraces)));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.bOverride_LumenSurfaceCacheResolution)));
		ASSERT_THAT(IsTrue(bool(Capture->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));

		Layer->SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_SceneColorHDR, Capture->CaptureSource.GetValue()));
	}

	TEST_METHOD(RecreatedCaptureComponentReceivesSelectedCaptureSettings)
	{
		Layer->SetSettings(ECompositeSceneCaptureSettings::Performance);
		CompositeActor->DestroySceneCaptures(Layer);

		UCompositeSceneCapture2DComponent* Recreated = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Recreated));
		ASSERT_THAT(IsFalse(Recreated->bUseRayTracingIfEnabled));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::None, Recreated->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Recreated->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));
	}

	TEST_METHOD(CustomCaptureSettingsPreservesManualOverridesAndDeprecatedSetterIsNoOp)
	{
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		Layer->SetSettings(ECompositeSceneCaptureSettings::Custom);
		Capture->bUseRayTracingIfEnabled = false;
		Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Layer->SetCustomRenderPass(false);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Custom, Layer->GetSettings()));
		ASSERT_THAT(AreEqual(Capture, Layer->GetSceneCaptureComponent()));
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());

		ASSERT_THAT(IsFalse(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalColorLDR, Capture->CaptureSource.GetValue()));
	}

	TEST_METHOD(CaptureSourceTracksMainRenderOutputAndInvertedAlphaMetadata)
	{
		Layer->SetActors({ TargetActor });
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		CompositeActor->MainRenderOutput = ECompositeMainRenderOutputMode::Default;
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalToneCurveHDR, Capture->CaptureSource.GetValue()));

		CompositeActor->MainRenderOutput = ECompositeMainRenderOutputMode::FinalColorHDR;
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalColorHDR, Capture->CaptureSource.GetValue()));

		CompositeActor->MainRenderOutput = ECompositeMainRenderOutputMode::FinalToneCurveHDR;
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalToneCurveHDR, Capture->CaptureSource.GetValue()));

		Layer->SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_SceneColorHDR, Capture->CaptureSource.GetValue()));
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));

		CompositeActor->MainRenderOutput = ECompositeMainRenderOutputMode::FinalColorHDR;
		Layer->SetSettings(ECompositeSceneCaptureSettings::Default);
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalColorHDR, Capture->CaptureSource.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));

		// Verify Custom capture-source metadata for opaque no-alpha, non-opacity GBuffer, and sRGB LDR sources.
		Layer->SetSettings(ECompositeSceneCaptureSettings::Custom);
		FSceneRenderingBulkObjectAllocator Allocator;
		UE::CompositeCore::FPassInputDecl EmptyInput;
		EmptyInput.Set<UE::CompositeCore::FPassExternalResourceDesc>({ UE::CompositeCore::ResourceId::BuiltInEmpty });

		{
			Capture->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDRNoAlpha;
			FCompositeTraversalContext Context;
			ASSERT_THAT(IsNotNull(Layer->GetProxy(EmptyInput, Context, Allocator)));
			ASSERT_THAT(AreEqual(1, Context.GetExternalTextures().Num()));
			ASSERT_THAT(IsTrue(Context.GetExternalTextures()[0].Metadata.bInvertedAlpha));
			ASSERT_THAT(AreEqual(UE::CompositeCore::EEncoding::Linear, Context.GetExternalTextures()[0].Metadata.Encoding));
		}

		{
			Capture->CaptureSource = ESceneCaptureSource::SCS_Normal;
			FCompositeTraversalContext Context;
			ASSERT_THAT(IsNotNull(Layer->GetProxy(EmptyInput, Context, Allocator)));
			ASSERT_THAT(AreEqual(1, Context.GetExternalTextures().Num()));
			ASSERT_THAT(IsFalse(Context.GetExternalTextures()[0].Metadata.bInvertedAlpha));
		}

		{
			Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
			FCompositeTraversalContext Context;
			ASSERT_THAT(IsNotNull(Layer->GetProxy(EmptyInput, Context, Allocator)));
			ASSERT_THAT(AreEqual(1, Context.GetExternalTextures().Num()));
			ASSERT_THAT(IsTrue(Context.GetExternalTextures()[0].Metadata.bInvertedAlpha));
			ASSERT_THAT(AreEqual(UE::CompositeCore::EEncoding::sRGB, Context.GetExternalTextures()[0].Metadata.Encoding));
		}
	}

	TEST_METHOD(PostLoadMigratesLegacyCustomRenderPassUsingCompositeCustomVersion)
	{
		// UHT strips the _DEPRECATED suffix from reflection names and marks the property CPF_Deprecated.
		FBoolProperty* DeprecatedProp = FindFProperty<FBoolProperty>(UCompositeLayerSceneCapture::StaticClass(), TEXT("bCustomRenderPass"));
		ASSERT_THAT(IsNotNull(DeprecatedProp));
		ASSERT_THAT(IsTrue(DeprecatedProp->HasAnyPropertyFlags(CPF_Deprecated)));

		// Serialize must register FCompositeCustomVersion on the archive.
		{
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes);
			Layer->Serialize(Writer);

			const FCustomVersion* Version = Writer.GetCustomVersions().GetVersion(UE::Composite::FCompositeCustomVersion::GUID);
			ASSERT_THAT(IsNotNull(Version));
			ASSERT_THAT(AreEqual(static_cast<int32>(UE::Composite::FCompositeCustomVersion::LatestVersion), Version->Version));
		}

		// Legacy version (< SceneCaptureSettings) with bCustomRenderPass_DEPRECATED = true migrates to CustomRenderPass.
		{
			UCompositeLayerSceneCapture* LegacyLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			DeprecatedProp->SetPropertyValue_InContainer(LegacyLayer, true);
			LegacyLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::BeforeCustomVersionWasAdded);

			ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::CustomRenderPass, LegacyLayer->GetSettings()));
			ASSERT_THAT(IsFalse(DeprecatedProp->GetPropertyValue_InContainer(LegacyLayer)));
		}

		// Legacy version (< SceneCaptureSettings) with bCustomRenderPass_DEPRECATED = false migrates to Default even if inherited CaptureSettings was CustomRenderPass.
		{
			UCompositeLayerSceneCapture* LegacyLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			LegacyLayer->SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
			DeprecatedProp->SetPropertyValue_InContainer(LegacyLayer, false);
			LegacyLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::BeforeCustomVersionWasAdded);

			ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Default, LegacyLayer->GetSettings()));
		}

		// Current version (>= SceneCaptureSettings) skips migration and preserves authored CaptureSettings (also verified via PostLoad).
		{
			UCompositeLayerSceneCapture* CurrentLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			CurrentLayer->SetSettings(ECompositeSceneCaptureSettings::Cinematic);
			CurrentLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::SceneCaptureSettings);
			ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Cinematic, CurrentLayer->GetSettings()));

			CurrentLayer->PostLoad();
			ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Cinematic, CurrentLayer->GetSettings()));
		}
	}

	TEST_METHOD(AllowPrimitiveAlphaHoldoutStaysDisabledInShowFlagSettings)
	{
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		TArray<FEngineShowFlagsSetting> Settings;
		Settings.Add(FEngineShowFlagsSetting{ TEXT("AllowPrimitiveAlphaHoldout"), true });
		Capture->SetShowFlagSettings(Settings);

		FProperty* ShowFlagProp = FindFProperty<FProperty>(USceneCaptureComponent::StaticClass(), TEXT("ShowFlagSettings"));
		ASSERT_THAT(IsNotNull(ShowFlagProp));
		FPropertyChangedEvent Event(ShowFlagProp, EPropertyChangeType::ValueSet);
		Capture->PostEditChangeProperty(Event);
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.As<FPrimitiveShowFlags>().AllowPrimitiveAlphaHoldout)));

		Capture->ReregisterComponent();
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.As<FPrimitiveShowFlags>().AllowPrimitiveAlphaHoldout)));
	}

	TEST_METHOD(CameraModeManualDisablesMirroringAndPreservesComponentSettings)
	{
		ACameraActor& MainCamera = Spawner->SpawnActor<ACameraActor>();
		CompositeActor->SetCameraActor(&MainCamera);

		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureCameraMode::MainView, Layer->GetCameraMode()));
		ASSERT_THAT(IsTrue(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsFalse(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&MainCamera), Capture->GetViewOwner()));

		Capture->bCameraCutThisFrame = false;
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::Manual);
		ASSERT_THAT(IsFalse(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsFalse(bool(Capture->bInheritMainViewCameraPostProcessSettings)));
		ASSERT_THAT(IsFalse(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(IsNull(Capture->GetViewOwner()));
		ASSERT_THAT(IsTrue(bool(Capture->bCameraCutThisFrame)));

		// Author manual transform, projection, and custom projection matrix; verify EndOfFrameUpdate preserves them.
		const FVector ManualLocation(120.0, -45.0, 300.0);
		const FRotator ManualRotation(-15.0, 60.0, 0.0);
		Capture->SetRelativeLocationAndRotation(ManualLocation, ManualRotation);
		Capture->ProjectionType = ECameraProjectionMode::Orthographic;
		Capture->FOVAngle = 42.0f;
		Capture->OrthoWidth = 750.0f;
		Capture->Overscan = 0.25f;
		Capture->bUseCustomProjectionMatrix = true;

		Capture->bCameraCutThisFrame = false;
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(IsFalse(bool(Capture->bCameraCutThisFrame)));
		ASSERT_THAT(IsTrue(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(IsTrue(Capture->GetRelativeLocation().Equals(ManualLocation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(IsTrue(Capture->GetRelativeRotation().Equals(ManualRotation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(AreEqual(ECameraProjectionMode::Orthographic, Capture->ProjectionType.GetValue()));
		ASSERT_THAT(IsNear(42.0f, Capture->FOVAngle, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(750.0f, Capture->OrthoWidth, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.25f, Capture->Overscan, KINDA_SMALL_NUMBER));

		// Round-trip through MainView and back to Manual.
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::MainView);
		ASSERT_THAT(IsTrue(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsTrue(bool(Capture->bInheritMainViewCameraPostProcessSettings)));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&MainCamera), Capture->GetViewOwner()));

		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::Manual);
		ASSERT_THAT(IsFalse(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsFalse(bool(Capture->bInheritMainViewCameraPostProcessSettings)));
		ASSERT_THAT(IsNull(Capture->GetViewOwner()));
		ASSERT_THAT(IsTrue(Capture->GetRelativeLocation().Equals(ManualLocation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(IsTrue(Capture->GetRelativeRotation().Equals(ManualRotation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(AreEqual(ECameraProjectionMode::Orthographic, Capture->ProjectionType.GetValue()));
		ASSERT_THAT(IsNear(42.0f, Capture->FOVAngle, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(750.0f, Capture->OrthoWidth, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.25f, Capture->Overscan, KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(CameraModeCameraActorSyncsTransformProjectionAndFallback)
	{
		ACameraActor& MainCamera = Spawner->SpawnActor<ACameraActor>();
		CompositeActor->SetCameraActor(&MainCamera);

		ACameraActor& CustomCamera = Spawner->SpawnActor<ACameraActor>();
		const FVector CustomLocation(500.0, 250.0, 180.0);
		const FRotator CustomRotation(-10.0, 135.0, 5.0);
		CustomCamera.SetActorLocationAndRotation(CustomLocation, CustomRotation);

		UCameraComponent* CustomCameraComponent = CustomCamera.GetCameraComponent();
		ASSERT_THAT(IsNotNull(CustomCameraComponent));
		CustomCameraComponent->FieldOfView = 55.0f;
		CustomCameraComponent->AspectRatio = 2.0f;
		CustomCameraComponent->bConstrainAspectRatio = true;
		CustomCameraComponent->Overscan = 0.2f;
		CustomCameraComponent->bEnableFirstPersonFieldOfView = true;
		CustomCameraComponent->FirstPersonFieldOfView = 70.0f;
		CustomCameraComponent->bEnableFirstPersonScale = true;
		CustomCameraComponent->FirstPersonScale = 0.5f;

		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		// Switching to CameraActor without a camera assigned falls back cleanly to MainView.
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::CameraActor);
		ASSERT_THAT(IsTrue(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsFalse(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&MainCamera), Capture->GetViewOwner()));

		// Assigning an actor without a UCameraComponent also stays on MainView fallback.
		Layer->SetCameraActor(TargetActor);
		ASSERT_THAT(IsTrue(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&MainCamera), Capture->GetViewOwner()));

		// Assigning a valid CameraActor syncs transform, projection, extra camera parameters, and view owner.
		Capture->bCameraCutThisFrame = false;
		Layer->SetCameraActor(&CustomCamera);
		ASSERT_THAT(IsFalse(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsTrue(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&CustomCamera), Capture->GetViewOwner()));
		ASSERT_THAT(IsTrue(bool(Capture->bCameraCutThisFrame)));
		ASSERT_THAT(IsTrue(Capture->GetComponentLocation().Equals(CustomLocation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(IsTrue(Capture->GetComponentRotation().Equals(CustomRotation, KINDA_SMALL_NUMBER)));
		ASSERT_THAT(IsTrue(bool(Capture->bEnableFirstPersonFieldOfView)));
		ASSERT_THAT(IsTrue(bool(Capture->bEnableFirstPersonScale)));
		ASSERT_THAT(IsNear(70.0f, Capture->FirstPersonFieldOfView, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.5f, Capture->FirstPersonScale, KINDA_SMALL_NUMBER));
		// Overscan is already baked into ViewInfo.FOV by GetCameraView, so component Overscan must stay 0 to avoid double overscan.
		ASSERT_THAT(IsNear(0.0f, Capture->Overscan, KINDA_SMALL_NUMBER));

		FMinimalViewInfo ExpectedViewInfo;
		CustomCameraComponent->GetCameraView(0.0f, ExpectedViewInfo);
		ASSERT_THAT(IsNear(ExpectedViewInfo.FOV, Capture->FOVAngle, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(Capture->CustomProjectionMatrix.Equals(ExpectedViewInfo.CalculateProjectionMatrix(), KINDA_SMALL_NUMBER)));

		// Subsequent EndOfFrameUpdate with the same camera updates movement without flagging a camera cut.
		Capture->bCameraCutThisFrame = false;
		const FVector MovedLocation(600.0, 260.0, 190.0);
		CustomCamera.SetActorLocation(MovedLocation);
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(IsFalse(bool(Capture->bCameraCutThisFrame)));
		ASSERT_THAT(IsTrue(Capture->GetComponentLocation().Equals(MovedLocation, KINDA_SMALL_NUMBER)));

		// ClearCameraActor reverts to MainView fallback and flags a camera cut.
		Layer->ClearCameraActor();
		ASSERT_THAT(IsTrue(Layer->GetCameraActor().IsNull()));
		ASSERT_THAT(IsTrue(bool(Capture->bMainViewCamera)));
		ASSERT_THAT(IsFalse(Capture->bUseCustomProjectionMatrix));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&MainCamera), Capture->GetViewOwner()));
		ASSERT_THAT(IsTrue(bool(Capture->bCameraCutThisFrame)));

		// On a multi-camera actor, CameraActor mode selects the active UCameraComponent over an inactive one.
		ACameraActor& MultiCamera = Spawner->SpawnActor<ACameraActor>();
		MultiCamera.GetCameraComponent()->FieldOfView = 30.0f;
		MultiCamera.GetCameraComponent()->Deactivate();
		UCameraComponent* SecondCamera = NewObject<UCameraComponent>(&MultiCamera, TEXT("ActiveSecondaryCamera"));
		SecondCamera->SetupAttachment(MultiCamera.GetRootComponent());
		SecondCamera->FieldOfView = 80.0f;
		SecondCamera->RegisterComponent();
		SecondCamera->Activate(true);

		Layer->SetCameraActor(&MultiCamera);
		ASSERT_THAT(IsNear(80.0f, Capture->FOVAngle, KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(CameraModeAndCustomRenderPassAreMutuallyExclusive)
	{
		TestRunner->AddExpectedMessage(TEXT("CustomRenderPass is incompatible with non-MainView CameraMode"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*IsRegex=*/ false);
		TestRunner->AddExpectedMessage(TEXT("CustomRenderPass requires CameraMode to be MainView"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*IsRegex=*/ false);
		TestRunner->AddExpectedMessage(TEXT("Render in Main Renderer is incompatible with non-MainView CameraMode"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*IsRegex=*/ false);

		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		Layer->SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
		ASSERT_THAT(IsTrue(Layer->IsUsingCustomRenderPass()));
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));

		// Selecting a non-MainView CameraMode exits CustomRenderPass to Default.
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::Manual);
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureCameraMode::Manual, Layer->GetCameraMode()));
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Default, Layer->GetSettings()));
		ASSERT_THAT(IsFalse(Layer->IsUsingCustomRenderPass()));
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));

		// Selecting CustomRenderPass resets CameraMode back to MainView.
		Layer->SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::CustomRenderPass, Layer->GetSettings()));
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureCameraMode::MainView, Layer->GetCameraMode()));
		ASSERT_THAT(IsTrue(Layer->IsUsingCustomRenderPass()));
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));

		// Custom capture settings with bRenderInMainRenderer enabled disables bRenderInMainRenderer when switching to non-MainView.
		Layer->SetSettings(ECompositeSceneCaptureSettings::Custom);
		Capture->bRenderInMainRenderer = true;
		ASSERT_THAT(IsTrue(Layer->IsUsingCustomRenderPass()));

		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::CameraActor);
		ASSERT_THAT(AreEqual(ECompositeSceneCaptureSettings::Custom, Layer->GetSettings()));
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsFalse(Layer->IsUsingCustomRenderPass()));

		// EndOfFrameUpdate also guards against bRenderInMainRenderer being toggled back on while not in MainView.
		Capture->bRenderInMainRenderer = true;
		Layer->OnEndOfFrameUpdate(CompositeActor->GetWorld());
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
	}

	TEST_METHOD(RecreatedCaptureComponentPreservesCameraMode)
	{
		ACameraActor& CustomCamera = Spawner->SpawnActor<ACameraActor>();
		Layer->SetSettings(ECompositeSceneCaptureSettings::Performance);
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::CameraActor);
		Layer->SetCameraActor(&CustomCamera);

		CompositeActor->DestroySceneCaptures(Layer);

		// Calling a camera setter after destruction must also apply the layer's selected capture settings on the recreated component.
		Layer->SetCameraMode(ECompositeSceneCaptureCameraMode::CameraActor);
		UCompositeSceneCapture2DComponent* Recreated = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Recreated));
		ASSERT_THAT(IsFalse(Recreated->bUseRayTracingIfEnabled));
		ASSERT_THAT(IsFalse(bool(Recreated->bMainViewCamera)));
		ASSERT_THAT(AreEqual(static_cast<const AActor*>(&CustomCamera), Recreated->GetViewOwner()));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
