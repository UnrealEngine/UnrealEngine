// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"
#include "Components/ActorTestSpawner.h"
#include "Components/CompositeSceneCapture2DComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CompositeActor.h"
#include "CompositeCustomVersion.h"
#include "CompositeRenderWork.h"
#include "Engine/StaticMeshActor.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "Passes/CompositePassBase.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryWriter.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "UObject/UnrealType.h"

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

	TEST_METHOD(PresetsConfigureSceneCaptureComponent)
	{
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		// Simulate a Custom override zeroing out PostProcessBlendWeight and duplicating TemporalAA entries.
		Capture->PostProcessBlendWeight = 0.0f;
		Capture->SetShowFlagSettings({
			FEngineShowFlagsSetting{ TEXT("TemporalAA"), true },
			FEngineShowFlagsSetting{ TEXT("TemporalAA"), true },
		});

		Layer->SetPreset(ECompositeSceneCapturePreset::Performance);
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsFalse(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(IsNear(1.0f, Capture->PostProcessBlendWeight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::None, Capture->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(AreEqual(EReflectionMethod::None, Capture->PostProcessSettings.ReflectionMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));

		Layer->SetPreset(ECompositeSceneCapturePreset::Cinematic);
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

		Layer->SetPreset(ECompositeSceneCapturePreset::Default);
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(IsTrue(Capture->bUseRayTracingIfEnabled));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::Lumen, Capture->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(AreEqual(EReflectionMethod::Lumen, Capture->PostProcessSettings.ReflectionMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.LumenFinalGatherScreenTraces)));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.LumenReflectionsScreenTraces)));
		ASSERT_THAT(IsFalse(bool(Capture->PostProcessSettings.bOverride_LumenSurfaceCacheResolution)));
		ASSERT_THAT(IsTrue(bool(Capture->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));

		Layer->SetPreset(ECompositeSceneCapturePreset::CustomRenderPass);
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_SceneColorHDR, Capture->CaptureSource.GetValue()));
	}

	TEST_METHOD(RecreatedCaptureComponentReceivesSelectedPreset)
	{
		Layer->SetPreset(ECompositeSceneCapturePreset::Performance);
		CompositeActor->DestroySceneCaptures(Layer);

		UCompositeSceneCapture2DComponent* Recreated = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Recreated));
		ASSERT_THAT(IsFalse(Recreated->bUseRayTracingIfEnabled));
		ASSERT_THAT(AreEqual(EDynamicGlobalIlluminationMethod::None, Recreated->PostProcessSettings.DynamicGlobalIlluminationMethod.GetValue()));
		ASSERT_THAT(IsFalse(bool(Recreated->ShowFlags.As<FPostProcessShowFlags>().TemporalAA)));
	}

	TEST_METHOD(CustomPresetPreservesManualOverridesAndDeprecatedSetterIsNoOp)
	{
		UCompositeSceneCapture2DComponent* Capture = Layer->GetSceneCaptureComponent();
		ASSERT_THAT(IsNotNull(Capture));

		Layer->SetPreset(ECompositeSceneCapturePreset::Custom);
		Capture->bUseRayTracingIfEnabled = false;
		Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Layer->SetCustomRenderPass(false);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ASSERT_THAT(AreEqual(ECompositeSceneCapturePreset::Custom, Layer->GetPreset()));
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

		Layer->SetPreset(ECompositeSceneCapturePreset::CustomRenderPass);
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_SceneColorHDR, Capture->CaptureSource.GetValue()));
		ASSERT_THAT(IsTrue(bool(Capture->bRenderInMainRenderer)));

		CompositeActor->MainRenderOutput = ECompositeMainRenderOutputMode::FinalColorHDR;
		Layer->SetPreset(ECompositeSceneCapturePreset::Default);
		ASSERT_THAT(AreEqual(ESceneCaptureSource::SCS_FinalColorHDR, Capture->CaptureSource.GetValue()));
		ASSERT_THAT(IsFalse(bool(Capture->bRenderInMainRenderer)));

		// Verify Custom capture-source metadata for opaque no-alpha, non-opacity GBuffer, and sRGB LDR sources.
		Layer->SetPreset(ECompositeSceneCapturePreset::Custom);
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

		// Legacy version (< SceneCapturePreset) with bCustomRenderPass_DEPRECATED = true migrates to CustomRenderPass.
		{
			UCompositeLayerSceneCapture* LegacyLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			DeprecatedProp->SetPropertyValue_InContainer(LegacyLayer, true);
			LegacyLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::BeforeCustomVersionWasAdded);

			ASSERT_THAT(AreEqual(ECompositeSceneCapturePreset::CustomRenderPass, LegacyLayer->GetPreset()));
			ASSERT_THAT(IsFalse(DeprecatedProp->GetPropertyValue_InContainer(LegacyLayer)));
		}

		// Legacy version (< SceneCapturePreset) with bCustomRenderPass_DEPRECATED = false migrates to Default even if inherited Preset was CustomRenderPass.
		{
			UCompositeLayerSceneCapture* LegacyLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			LegacyLayer->SetPreset(ECompositeSceneCapturePreset::CustomRenderPass);
			DeprecatedProp->SetPropertyValue_InContainer(LegacyLayer, false);
			LegacyLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::BeforeCustomVersionWasAdded);

			ASSERT_THAT(AreEqual(ECompositeSceneCapturePreset::Default, LegacyLayer->GetPreset()));
		}

		// Current version (>= SceneCapturePreset) skips migration and preserves authored Preset (also verified via PostLoad).
		{
			UCompositeLayerSceneCapture* CurrentLayer = NewObject<UCompositeLayerSceneCapture>(CompositeActor);
			CurrentLayer->SetPreset(ECompositeSceneCapturePreset::Cinematic);
			CurrentLayer->MigrateDeprecatedProperties(UE::Composite::FCompositeCustomVersion::SceneCapturePreset);
			ASSERT_THAT(AreEqual(ECompositeSceneCapturePreset::Cinematic, CurrentLayer->GetPreset()));

			CurrentLayer->PostLoad();
			ASSERT_THAT(AreEqual(ECompositeSceneCapturePreset::Cinematic, CurrentLayer->GetPreset()));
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
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.AllowPrimitiveAlphaHoldout)));

		Capture->ReregisterComponent();
		ASSERT_THAT(IsFalse(bool(Capture->ShowFlags.AllowPrimitiveAlphaHoldout)));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
