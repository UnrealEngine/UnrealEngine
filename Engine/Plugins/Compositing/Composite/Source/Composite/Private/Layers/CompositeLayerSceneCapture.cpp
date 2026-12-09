// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Layers/CompositeLayerSceneCapture.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "Camera/CameraComponent.h"
#include "CompositeActor.h"
#include "CompositeCustomVersion.h"
#include "CompositeModule.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CompositeSceneCapture2DComponent.h"
#include "CompositeRenderTargetPool.h"
#include "CompositeWorldSubsystem.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/TransactionObjectEvent.h"
#include "Passes/CompositePassMasking.h"
#include "SceneView.h"
#include "UObject/Package.h"

namespace UE::Composite::Private
{
	/** Resolve the scene capture source from the composite actor output mode and settings. */
	ESceneCaptureSource GetSceneCaptureLayerCaptureSource(const ACompositeActor& CompositeActor, ECompositeSceneCaptureSettings Settings)
	{
		if (Settings == ECompositeSceneCaptureSettings::CustomRenderPass)
		{
			return ESceneCaptureSource::SCS_SceneColorHDR;
		}

		return CompositeActor.MainRenderOutput == ECompositeMainRenderOutputMode::FinalColorHDR
			? ESceneCaptureSource::SCS_FinalColorHDR
			: ESceneCaptureSource::SCS_FinalToneCurveHDR;
	}

	/**
	 * Returns true for capture sources whose alpha channel encodes inverted opacity (0 = opaque, 1 = transparent),
	 * including SCS_SceneColorHDRNoAlpha whose shader outputs alpha = 0 (opaque under inverted-alpha convention).
	 */
	bool CaptureSourceUsesInvertedAlpha(ESceneCaptureSource InCaptureSource)
	{
		switch (InCaptureSource)
		{
		case ESceneCaptureSource::SCS_SceneColorHDR:
		case ESceneCaptureSource::SCS_SceneColorHDRNoAlpha:
		case ESceneCaptureSource::SCS_FinalColorLDR:
		case ESceneCaptureSource::SCS_FinalColorHDR:
		case ESceneCaptureSource::SCS_FinalToneCurveHDR:
			return true;
		default:
			return false;
		}
	}

	/** Set or clear all matching show flag overrides on a scene capture component via ShowFlagSettings. */
	void SetSceneCaptureShowFlagOverride(USceneCaptureComponent& InCaptureComponent, const FString& InFlagName, TOptional<bool> InOverrideValue)
	{
		TArray<FEngineShowFlagsSetting> Settings = InCaptureComponent.GetShowFlagSettings();
		const int32 RemovedCount = Settings.RemoveAll([&InFlagName](const FEngineShowFlagsSetting& Entry)
		{
			return Entry.ShowFlagName.Equals(InFlagName, ESearchCase::IgnoreCase);
		});

		if (InOverrideValue.IsSet())
		{
			FEngineShowFlagsSetting NewSetting;
			NewSetting.ShowFlagName = InFlagName;
			NewSetting.Enabled = InOverrideValue.GetValue();
			Settings.Add(MoveTemp(NewSetting));
		}

		if (RemovedCount > 0 || InOverrideValue.IsSet())
		{
			InCaptureComponent.SetShowFlagSettings(Settings);
		}
	}

	/** Return the first active UCameraComponent on InActor, falling back to the first valid UCameraComponent if none is active. */
	UCameraComponent* FindActiveCameraComponent(const AActor* InActor)
	{
		if (!IsValid(InActor))
		{
			return nullptr;
		}

		UCameraComponent* FallbackCamera = nullptr;
		TInlineComponentArray<UCameraComponent*> CameraComponents;
		InActor->GetComponents(CameraComponents);
		for (UCameraComponent* CameraComponent : CameraComponents)
		{
			if (IsValid(CameraComponent))
			{
				if (CameraComponent->IsActive())
				{
					return CameraComponent;
				}
				if (!FallbackCamera)
				{
					FallbackCamera = CameraComponent;
				}
			}
		}

		return FallbackCamera;
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
UCompositeLayerSceneCapture::UCompositeLayerSceneCapture(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
#if WITH_EDITORONLY_DATA
	, bCustomRenderPass_DEPRECATED{ false }
#endif
	, RenderTargetResolution{ FCompositeRenderTargetPool::DefaultSize }
	, bVisibleInSceneCaptureOnly{ true } // By default, registered meshes will no longer be visible in the main render
	, Settings{ ECompositeSceneCaptureSettings::Default }
	, CameraMode{ ECompositeSceneCaptureCameraMode::MainView }
{
	Operation = ECompositeCoreMergeOp::Over;

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		constexpr bool bEnabled = true;
		RegisterEndOfFrameUpdate(bEnabled);
	}
}

UCompositeLayerSceneCapture::~UCompositeLayerSceneCapture() = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UCompositeLayerSceneCapture::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(UE::Composite::FCompositeCustomVersion::GUID);

	Super::Serialize(Ar);
}

void UCompositeLayerSceneCapture::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	MigrateDeprecatedProperties(GetLinkerCustomVersion(UE::Composite::FCompositeCustomVersion::GUID));
#endif
}

#if WITH_EDITORONLY_DATA
void UCompositeLayerSceneCapture::MigrateDeprecatedProperties(int32 InCompositeCustomVersion)
{
	if (InCompositeCustomVersion < UE::Composite::FCompositeCustomVersion::SceneCaptureSettings)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Settings = bCustomRenderPass_DEPRECATED
			? ECompositeSceneCaptureSettings::CustomRenderPass
			: ECompositeSceneCaptureSettings::Default;
		bCustomRenderPass_DEPRECATED = false;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}
#endif

void UCompositeLayerSceneCapture::OnRenderingStateChange(ECompositeStateChangeType ChangeType)
{
	if (!bVisibleInSceneCaptureOnly)
	{
		return;
	}

	if (ChangeType == ECompositeStateChangeType::Activate && IsRendering())
	{
		UpdatePrimitiveVisibilityState(true);
	}
	else
	{
		const ACompositeActor* ExcludedOwner = (ChangeType == ECompositeStateChangeType::Release) ? GetTypedOuter<ACompositeActor>() : nullptr;
		RestorePrimitiveVisibilityState(ERestoreVisibilityMode::IfManaged, ExcludedOwner);
	}
}

void UCompositeLayerSceneCapture::OnRemoved(ACompositeActor* LastOwner)
{
	// Note: We don't use IsValid(..) since destruction should proceed even if the actor is pending kill.
	if (LastOwner != nullptr)
	{
		LastOwner->DestroySceneCaptures(this);
	}

	CachedCaptureComponent.Reset();
	bLastSyncedMainViewCamera = true;
	bAppliedCustomProjectionMatrix = false;
	LastSyncedCameraActor.Reset();

	RestorePrimitiveVisibilityState();
}

void UCompositeLayerSceneCapture::BeginDestroy()
{
	Super::BeginDestroy();

	OnRemoved(GetTypedOuter<ACompositeActor>()); // Redundant remove call for safety
}

#if WITH_EDITOR
void UCompositeLayerSceneCapture::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

	if (!PropertyAboutToChange)
	{
		return;
	}

	const FName PropertyName = PropertyAboutToChange->GetFName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		RestorePrimitiveVisibilityState();
		SpawnableBindings.CachePreEditState(Actors);
	}
}

void UCompositeLayerSceneCapture::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();
	
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		SetActorsInternal(MoveTemp(Actors));
		SpawnableBindings.SyncOnPropertyChange(Actors, GetWorld());
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Settings))
	{
		SetSettings(Settings);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CameraMode))
	{
		SetCameraMode(CameraMode);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CameraActor))
	{
		// SetCameraActor's early-out would short-circuit here since the property editor already wrote CameraActor.
		DetectAndStoreCameraSpawnableBinding(CameraActor.Get());

		if (UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent())
		{
			UpdateCameraSettings(*SceneCaptureComponent);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bVisibleInSceneCaptureOnly))
	{
		SetVisibleInSceneCaptureOnly(bVisibleInSceneCaptureOnly);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, RenderTargetResolution))
	{
		SetRenderTargetResolution(RenderTargetResolution);
	}
}

void UCompositeLayerSceneCapture::PreEditUndo()
{
	Super::PreEditUndo();

	RestorePrimitiveVisibilityState();
}

void UCompositeLayerSceneCapture::PostEditUndo()
{
	Super::PostEditUndo();

	// Actors and SpawnableBindings.Bindings are both UPROPERTY on this object, so the transaction
	// system restores them atomically — the parallel-array invariant is preserved without an
	// explicit SyncOnPropertyChange. SetActorsInternal is re-run to refresh non-transactional
	// state (primitive visibility, scene capture component setup) that the transaction does not capture.
	SetActorsInternal(MoveTemp(Actors));

	if (UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode::None))
	{
		if (Settings != ECompositeSceneCaptureSettings::Custom)
		{
			ApplySettings(*SceneCaptureComponent);
		}
		UpdateCaptureSource(*SceneCaptureComponent);
		UpdateCameraSettings(*SceneCaptureComponent);
	}
}

void UCompositeLayerSceneCapture::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	if (TransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo &&
		TransactionEvent.GetChangedProperties().Contains(GET_MEMBER_NAME_CHECKED(ThisClass, RenderTargetResolution)))
	{
		/**
		* When a resolution change is undone, the previous render targets are deserialized & replaced.
		* This leaves previous assignments invalid so we make sure to return them to the pool.
		*/
		if (UCompositeSceneCapture2DComponent* CaptureComponent = FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode::None))
		{
			FCompositeRenderTargetPool::Get().ReleaseAssigneeTargets(CaptureComponent);
		}
	}
}
#endif

void UCompositeLayerSceneCapture::OnEndOfFrameUpdate(UWorld* InWorld)
{
	if (!IsValid(InWorld) || InWorld != GetWorld())
	{
		return;
	}

	if (SpawnableBindings.TickResolveStale(Actors, InWorld, GetUniqueID()))
	{
		if (bVisibleInSceneCaptureOnly && IsRendering())
		{
			UpdatePrimitiveVisibilityState(true);
		}
	}

	const bool bThrottledTick = (GFrameCounter + GetUniqueID()) % 60 == 0;
	if (CameraMode == ECompositeSceneCaptureCameraMode::CameraActor
		&& CameraSpawnableBinding.IsValid()
		&& !CameraActor.IsLoaded()
		&& bThrottledTick)
	{
		if (AActor* ResolvedCamera = UE::Composite::TryResolveSpawnable(CameraSpawnableBinding, InWorld))
		{
			CameraActor = ResolvedCamera;
		}
	}

	/**
	* In order to retain the ability to reference actors in sublevels, we prefer using weak pointer components on scene captures. However,
	* primitive components may often be recreated (see RerunConstructionScripts(), FStaticMeshComponentRecreateRenderStateContext, dynamic
	* text primitives, etc). To prevent issues with destroyed primitives disappearing in our scene captures, we re-register them every frame.
	*/
	UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent();
	if (IsValid(SceneCaptureComponent))
	{
		UpdateCaptureSource(*SceneCaptureComponent);
		UpdateCameraSettings(*SceneCaptureComponent);
		SceneCaptureComponent->ShowFlags.AsMutable<FPrimitiveShowFlags>().SetAllowPrimitiveAlphaHoldout(false);
		UpdateSceneCaptureComponents(*SceneCaptureComponent, Actors);
	}
}

void UCompositeLayerSceneCapture::SetIsEnabled(bool bInEnabled)
{
	Super::SetIsEnabled(bInEnabled);

	if (bVisibleInSceneCaptureOnly)
	{
		if (IsRendering())
		{
			UpdatePrimitiveVisibilityState(true);
		}
		else
		{
			RestorePrimitiveVisibilityState();
		}
	}
}

bool UCompositeLayerSceneCapture::GetIsActive() const
{
	return Super::GetIsActive()
		&& IsValid(GetTypedOuter<ACompositeActor>())
		&& !Actors.IsEmpty();
}

FCompositeCorePassProxy* UCompositeLayerSceneCapture::GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const
{
	using namespace UE::CompositeCore;

	UCompositeSceneCapture2DComponent* CaptureComponent = FindOrCreateSceneCaptureComponent();
	if (!ensure(IsValid(CaptureComponent)))
	{
		return nullptr;
	}

	UpdateCaptureSource(*CaptureComponent);

	FCompositeRenderTargetPool::Get().ConditionalAcquireTarget(CaptureComponent, CaptureComponent->TextureTarget, RenderTargetResolution);

	FResourceMetadata Metadata = {};
	Metadata.bInvertedAlpha = UE::Composite::Private::CaptureSourceUsesInvertedAlpha(CaptureComponent->CaptureSource);
	if (CaptureComponent->CaptureSource == ESceneCaptureSource::SCS_FinalColorLDR)
	{
		Metadata.Encoding = EEncoding::sRGB;
	}
	Metadata.bDistorted = CaptureComponent->ShowFlags.As<FPostProcessShowFlags>().LensDistortion;
	Metadata.DebugName = TEXT("CompositeSceneCaptureTex");

	const ResourceId TexId = InContext.FindOrCreateExternalTexture(CaptureComponent->TextureTarget, Metadata);

	const FPassInputDecl PassInput = GetSharedLayerPassChain(InContext, [this, TexId, &InContext, &InFrameAllocator]()
	{
		FPassInputDecl ChainInput;
		ChainInput.Set<FPassExternalResourceDesc>({ TexId });

		AddChildPasses(ChainInput, InContext, InFrameAllocator, LayerPasses);
		return ChainInput;
	});

	FPassInputDeclArray Inputs;
	Inputs.SetNum(FixedNumLayerInputs);
	Inputs[0] = PassInput;
	Inputs[1] = InputDecl;

	return InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), GetMergeOperation(InContext), TEXT("SceneCapture"), ELensDistortionHandling::Disabled);
}

const TArray<TSoftObjectPtr<AActor>> UCompositeLayerSceneCapture::GetActors() const
{
	return Actors;
}

void UCompositeLayerSceneCapture::SetActors(TArray<TSoftObjectPtr<AActor>> InActors)
{
	SpawnableBindings.CachePreEditState(Actors);
	SetActorsInternal(MoveTemp(InActors));
	SpawnableBindings.SyncOnPropertyChange(Actors, GetWorld());
}

void UCompositeLayerSceneCapture::SetActorsInternal(TArray<TSoftObjectPtr<AActor>> InActors)
{
	RestorePrimitiveVisibilityState();

	Actors = MoveTemp(InActors);

	if (bVisibleInSceneCaptureOnly && IsRendering())
	{
		UpdatePrimitiveVisibilityState(true);
	}

	USceneCaptureComponent2D* SceneCaptureComponent = FindOrCreateSceneCaptureComponent();
	if (IsValid(SceneCaptureComponent))
	{
		// First, we empty show-only actors since our previous logic used them
		SceneCaptureComponent->ShowOnlyActors.Empty();

		UpdateSceneCaptureComponents(*SceneCaptureComponent, Actors);
	}
}

bool UCompositeLayerSceneCapture::IsCustomRenderPass() const
{
	return Settings == ECompositeSceneCaptureSettings::CustomRenderPass;
}

void UCompositeLayerSceneCapture::SetCustomRenderPass(bool bInIsFastRenderPass)
{
	if (bInIsFastRenderPass)
	{
		SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass);
	}
	else if (Settings == ECompositeSceneCaptureSettings::CustomRenderPass)
	{
		SetSettings(ECompositeSceneCaptureSettings::Default);
	}
}

void UCompositeLayerSceneCapture::SetSettings(ECompositeSceneCaptureSettings InSettings)
{
	Settings = InSettings;

	if (Settings == ECompositeSceneCaptureSettings::CustomRenderPass && CameraMode != ECompositeSceneCaptureCameraMode::MainView)
	{
		UE_LOGF(LogComposite, Warning, "Scene Capture layer '%ls': CustomRenderPass requires CameraMode to be MainView; resetting CameraMode to MainView.", *GetName());
		CameraMode = ECompositeSceneCaptureCameraMode::MainView;
	}

	UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode::None);
	if (IsValid(SceneCaptureComponent))
	{
#if WITH_EDITOR
		SceneCaptureComponent->Modify();
#endif
		if (Settings != ECompositeSceneCaptureSettings::Custom)
		{
			ApplySettings(*SceneCaptureComponent);
		}

		UpdateCaptureSource(*SceneCaptureComponent);
		UpdateCameraSettings(*SceneCaptureComponent);
	}
}

void UCompositeLayerSceneCapture::SetCameraMode(ECompositeSceneCaptureCameraMode InCameraMode)
{
	CameraMode = InCameraMode;

	UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent();

	if (CameraMode != ECompositeSceneCaptureCameraMode::MainView)
	{
		if (Settings == ECompositeSceneCaptureSettings::CustomRenderPass)
		{
			UE_LOGF(LogComposite, Warning, "Scene Capture layer '%ls': CustomRenderPass is incompatible with non-MainView CameraMode; switching Settings to Default.", *GetName());
			Settings = ECompositeSceneCaptureSettings::Default;

			if (IsValid(SceneCaptureComponent))
			{
#if WITH_EDITOR
				SceneCaptureComponent->Modify();
#endif
				ApplySettings(*SceneCaptureComponent);
			}
		}
		else if (Settings == ECompositeSceneCaptureSettings::Custom && IsValid(SceneCaptureComponent) && SceneCaptureComponent->bRenderInMainRenderer)
		{
			UE_LOGF(LogComposite, Warning, "Scene Capture layer '%ls': Render in Main Renderer is incompatible with non-MainView CameraMode; disabling bRenderInMainRenderer.", *GetName());
#if WITH_EDITOR
			SceneCaptureComponent->Modify();
#endif
			SceneCaptureComponent->bRenderInMainRenderer = false;
		}
	}

	if (IsValid(SceneCaptureComponent))
	{
#if WITH_EDITOR
		SceneCaptureComponent->Modify();
#endif
		UpdateCaptureSource(*SceneCaptureComponent);
		UpdateCameraSettings(*SceneCaptureComponent);
	}
}

void UCompositeLayerSceneCapture::SetCameraActor(const TSoftObjectPtr<AActor>& InCameraActor)
{
	// Skip redundant work when Sequencer evaluation calls this repeatedly with the same actor.
	if (CameraActor.ToSoftObjectPath() == InCameraActor.ToSoftObjectPath())
	{
		return;
	}

	CameraActor = InCameraActor;

	// Update (or clear) the spawnable binding whenever a non-null target is assigned.
	// On a null InCameraActor we preserve CameraSpawnableBinding so OnEndOfFrameUpdate can re-resolve
	// through Sequencer despawns and track-section boundaries. Use ClearCameraActor() to fully clear.
	if (!CameraActor.IsNull())
	{
		DetectAndStoreCameraSpawnableBinding(CameraActor.Get());
	}

	if (UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent())
	{
		UpdateCameraSettings(*SceneCaptureComponent);
	}
}

void UCompositeLayerSceneCapture::ClearCameraActor()
{
#if WITH_EDITOR
	Modify();
#endif
	CameraActor.Reset();
	DetectAndStoreCameraSpawnableBinding(nullptr);

	if (UCompositeSceneCapture2DComponent* SceneCaptureComponent = FindOrCreateSceneCaptureComponent())
	{
		UpdateCameraSettings(*SceneCaptureComponent);
	}
}

void UCompositeLayerSceneCapture::DetectAndStoreCameraSpawnableBinding(AActor* InActor)
{
	CameraSpawnableBinding = UE::Composite::DetectSpawnableBinding(InActor, GetWorld());
}

bool UCompositeLayerSceneCapture::IsUsingCustomRenderPass() const
{
	if (Settings == ECompositeSceneCaptureSettings::CustomRenderPass)
	{
		return true;
	}

	if (Settings == ECompositeSceneCaptureSettings::Custom)
	{
		if (const UCompositeSceneCapture2DComponent* CaptureComponent = CachedCaptureComponent.Get())
		{
			return CaptureComponent->bRenderInMainRenderer;
		}
	}

	return false;
}

bool UCompositeLayerSceneCapture::IsVisibleInSceneCaptureOnly() const
{
	return bVisibleInSceneCaptureOnly;
}

void UCompositeLayerSceneCapture::SetVisibleInSceneCaptureOnly(bool bInVisible)
{
	bVisibleInSceneCaptureOnly = bInVisible;

	if (bVisibleInSceneCaptureOnly)
	{
		if (IsRendering())
		{
			UpdatePrimitiveVisibilityState(true);
		}
	}
	else
	{
		RestorePrimitiveVisibilityState(ERestoreVisibilityMode::Force);
	}
}

void UCompositeLayerSceneCapture::SetRenderTargetResolution(FIntPoint InRenderTargetResolution)
{
	RenderTargetResolution.X = FMath::Max(InRenderTargetResolution.X, 1);
	RenderTargetResolution.Y = FMath::Max(InRenderTargetResolution.Y, 1);

	if (CameraMode == ECompositeSceneCaptureCameraMode::CameraActor)
	{
		if (UCompositeSceneCapture2DComponent* SceneCaptureComponent = CachedCaptureComponent.Get())
		{
			UpdateCameraSettings(*SceneCaptureComponent);
		}
	}
}

UCompositeSceneCapture2DComponent* UCompositeLayerSceneCapture::GetSceneCaptureComponent()
{
	return FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode::ApplySettingsIfCreated);
}

UCompositeSceneCapture2DComponent* UCompositeLayerSceneCapture::FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode InInitMode) const
{
	if (UCompositeSceneCapture2DComponent* Existing = CachedCaptureComponent.Get())
	{
		return Existing;
	}

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (IsValid(CompositeActor))
	{
		UCompositeSceneCapture2DComponent* CaptureComponent = CompositeActor->FindOrCreateSceneCapture<UCompositeSceneCapture2DComponent>(this);
		CachedCaptureComponent = CaptureComponent;

		if (IsValid(CaptureComponent) && InInitMode == ESceneCaptureInitMode::ApplySettingsIfCreated)
		{
			// Newly created or recreated components start with Default constructor settings; apply non-default settings immediately.
			if (Settings != ECompositeSceneCaptureSettings::Custom && Settings != ECompositeSceneCaptureSettings::Default)
			{
				ApplySettings(*CaptureComponent);
			}
			UpdateCaptureSource(*CaptureComponent);
			UpdateCameraSettings(*CaptureComponent);
		}

		return CaptureComponent;
	}

	return nullptr;
}

bool UCompositeLayerSceneCapture::IsRendering() const
{
	if (GetIsEnabled())
	{
		const ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();

		return IsValid(CompositeActor)
			&& CompositeActor->GetCompositeLayers().Contains(this)
			&& CompositeActor->IsRendering();
	}

	return false;
}

void UCompositeLayerSceneCapture::CollectActorsClaimedByOtherLayers(TSet<const AActor*>& OutClaimedActors, const ACompositeActor* InExcludedOwner) const
{
	auto CollectFromCompositeActor = [this, &OutClaimedActors, InExcludedOwner](const ACompositeActor* InCompositeActor)
	{
		if (!IsValid(InCompositeActor) || InCompositeActor == InExcludedOwner || InCompositeActor->IsActorBeingDestroyed() || !InCompositeActor->IsRendering())
		{
			return;
		}

		for (const TObjectPtr<UCompositeLayerBase>& Layer : InCompositeActor->GetCompositeLayers())
		{
			if (!IsValid(Layer) || !Layer->GetIsEnabled())
			{
				continue;
			}

			if (const UCompositeLayerSceneCapture* OtherLayer = Cast<UCompositeLayerSceneCapture>(Layer))
			{
				if (OtherLayer != this && OtherLayer->IsVisibleInSceneCaptureOnly())
				{
					for (const TSoftObjectPtr<AActor>& OtherSoftActor : OtherLayer->Actors)
					{
						if (const AActor* ClaimedActor = OtherSoftActor.Get())
						{
							OutClaimedActors.Add(ClaimedActor);
						}
					}
				}
			}

			for (const TObjectPtr<UCompositePassBase>& SubPass : Layer->LayerPasses)
			{
				if (const UCompositePassMasking* MaskPass = Cast<UCompositePassMasking>(SubPass))
				{
					if (MaskPass->GetIsEnabled() && MaskPass->GetMaskingMode() == ECompositeMaskingMode::Geometry && MaskPass->IsVisibleInSceneCaptureOnly())
					{
						for (const TSoftObjectPtr<AActor>& MaskSoftActor : MaskPass->GetMaskActors())
						{
							if (const AActor* ClaimedActor = MaskSoftActor.Get())
							{
								OutClaimedActors.Add(ClaimedActor);
							}
						}
					}
				}
			}
		}
	};

	const ACompositeActor* OwningActor = GetTypedOuter<ACompositeActor>();
	bool bCheckedOwningActor = false;

	const UWorld* World = GetWorld();
	if (const UCompositeWorldSubsystem* Subsystem = IsValid(World) ? World->GetSubsystem<UCompositeWorldSubsystem>() : nullptr)
	{
		for (const TWeakObjectPtr<ACompositeActor>& WeakActor : Subsystem->GetActors())
		{
			const ACompositeActor* RegisteredActor = WeakActor.Get();
			if (RegisteredActor == OwningActor)
			{
				bCheckedOwningActor = true;
			}
			CollectFromCompositeActor(RegisteredActor);
		}
	}

	if (!bCheckedOwningActor)
	{
		CollectFromCompositeActor(OwningActor);
	}
}

void UCompositeLayerSceneCapture::UpdatePrimitiveVisibilityState(bool bInVisibleInSceneCaptureOnly, const ACompositeActor* InExcludedOwner) const
{
	TSet<const AActor*> ClaimedActors;
	if (!bInVisibleInSceneCaptureOnly)
	{
		CollectActorsClaimedByOtherLayers(ClaimedActors, InExcludedOwner);
	}

	for (const TSoftObjectPtr<AActor>& SoftActor : Actors)
	{
		if (const AActor* Actor = SoftActor.Get())
		{
			if (!bInVisibleInSceneCaptureOnly && ClaimedActors.Contains(Actor))
			{
				continue;
			}

			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
				{
					if (PrimitiveComponent->bVisibleInSceneCaptureOnly != bInVisibleInSceneCaptureOnly)
					{
						PrimitiveComponent->Modify();
						PrimitiveComponent->SetVisibleInSceneCaptureOnly(bInVisibleInSceneCaptureOnly);
					}
				}
			}
		}
	}
}

void UCompositeLayerSceneCapture::RestorePrimitiveVisibilityState(ERestoreVisibilityMode InMode, const ACompositeActor* InExcludedOwner) const
{
	if (InMode == ERestoreVisibilityMode::IfManaged && !bVisibleInSceneCaptureOnly)
	{
		return;
	}

	// Restore current actors to class default, in case they have been deleted or removed.
	const UPrimitiveComponent* CDO = UPrimitiveComponent::StaticClass()->GetDefaultObject<UPrimitiveComponent>();

	UpdatePrimitiveVisibilityState(CDO->bVisibleInSceneCaptureOnly, InExcludedOwner);
}

void UCompositeLayerSceneCapture::UpdateCaptureSource(UCompositeSceneCapture2DComponent& InCaptureComponent) const
{
	if (Settings == ECompositeSceneCaptureSettings::Custom)
	{
		if (CameraMode != ECompositeSceneCaptureCameraMode::MainView && InCaptureComponent.bRenderInMainRenderer)
		{
			InCaptureComponent.bRenderInMainRenderer = false;
		}
		return;
	}

	const ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return;
	}

	InCaptureComponent.bRenderInMainRenderer = (Settings == ECompositeSceneCaptureSettings::CustomRenderPass) && (CameraMode == ECompositeSceneCaptureCameraMode::MainView);
	InCaptureComponent.CaptureSource = UE::Composite::Private::GetSceneCaptureLayerCaptureSource(*CompositeActor, Settings);
}

void UCompositeLayerSceneCapture::UpdateCameraSettings(UCompositeSceneCapture2DComponent& InCaptureComponent) const
{
	bool bUsingMainViewCamera = true;
	const AActor* ActiveCameraActor = nullptr;

	auto ClearLayerCustomProjectionMatrix = [this, &InCaptureComponent]()
	{
		if (bAppliedCustomProjectionMatrix)
		{
			InCaptureComponent.bUseCustomProjectionMatrix = false;
			bAppliedCustomProjectionMatrix = false;
		}
	};

	switch (CameraMode)
	{
	case ECompositeSceneCaptureCameraMode::CameraActor:
		{
			AActor* ResolvedActor = CameraActor.Get();
			UCameraComponent* SourceCameraComponent = UE::Composite::Private::FindActiveCameraComponent(ResolvedActor);

			if (IsValid(SourceCameraComponent))
			{
				bUsingMainViewCamera = false;
				ActiveCameraActor = ResolvedActor;

				InCaptureComponent.bMainViewCamera = false;
				InCaptureComponent.SetViewOwnerOverride(ResolvedActor);

				// Pass 0 delta time so querying the view does not advance CineCamera smooth focus interpolation.
				FMinimalViewInfo ViewInfo;
				SourceCameraComponent->GetCameraView(0.0f, ViewInfo);

				// Copies Location, Rotation, FOVAngle, ProjectionType, OrthoWidth, FirstPersonFOV/Scale.
				InCaptureComponent.SetCameraView(ViewInfo);

				// Copy additional camera parameters that USceneCaptureComponent2D::SetCameraView does not transfer.
				InCaptureComponent.bEnableFirstPersonFieldOfView = ViewInfo.bUseFirstPersonParameters;
				InCaptureComponent.bEnableFirstPersonScale = ViewInfo.bUseFirstPersonParameters;
				InCaptureComponent.bOverride_CustomNearClippingPlane = (ViewInfo.PerspectiveNearClipPlane >= 0.0f);
				if (ViewInfo.PerspectiveNearClipPlane >= 0.0f)
				{
					InCaptureComponent.CustomNearClippingPlane = ViewInfo.PerspectiveNearClipPlane;
				}
				InCaptureComponent.bAutoCalculateOrthoPlanes = ViewInfo.bAutoCalculateOrthoPlanes;
				InCaptureComponent.AutoPlaneShift = ViewInfo.AutoPlaneShift;
				InCaptureComponent.bUpdateOrthoPlanes = ViewInfo.bUpdateOrthoPlanes;
				InCaptureComponent.bUseCameraHeightAsViewTarget = ViewInfo.bUseCameraHeightAsViewTarget;
				// GetCameraView already applied Overscan to ViewInfo.FOV / OrthoWidth; avoid double-applying it.
				InCaptureComponent.Overscan = 0.0f;

				// Build the exact projection matrix from ViewInfo (preserving CineCamera filmback, off-center projection, near clip, and ortho planes).
				const FIntRect ViewRect(0, 0, FMath::Max(RenderTargetResolution.X, 1), FMath::Max(RenderTargetResolution.Y, 1));
				FSceneViewProjectionData ProjectionData;
				ProjectionData.ViewOrigin = ViewInfo.Location;
				ProjectionData.ViewRotationMatrix = FInverseRotationMatrix(ViewInfo.Rotation) * FMatrix(
					FPlane(0, 0, 1, 0),
					FPlane(1, 0, 0, 0),
					FPlane(0, 1, 0, 0),
					FPlane(0, 0, 0, 1));
				ProjectionData.SetViewRectangle(ViewRect);
				FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(ViewInfo, AspectRatio_MaintainXFOV, ViewRect, ProjectionData);

				InCaptureComponent.bUseCustomProjectionMatrix = true;
				InCaptureComponent.CustomProjectionMatrix = ProjectionData.ProjectionMatrix;
				bAppliedCustomProjectionMatrix = true;
			}
			else
			{
				// Fall back to MainView until a valid CameraActor with a UCameraComponent is assigned or resolved.
				InCaptureComponent.bMainViewCamera = true;
				ClearLayerCustomProjectionMatrix();
				InCaptureComponent.SetViewOwnerOverride(TOptional<const AActor*>());
			}
		}
		break;

	case ECompositeSceneCaptureCameraMode::Manual:
		bUsingMainViewCamera = false;
		InCaptureComponent.bMainViewCamera = false;
		ClearLayerCustomProjectionMatrix();
		InCaptureComponent.SetViewOwnerOverride(static_cast<const AActor*>(nullptr));
		break;

	case ECompositeSceneCaptureCameraMode::MainView:
	default:
		InCaptureComponent.bMainViewCamera = true;
		ClearLayerCustomProjectionMatrix();
		InCaptureComponent.SetViewOwnerOverride(TOptional<const AActor*>());
		break;
	}

	if (Settings != ECompositeSceneCaptureSettings::Custom)
	{
		InCaptureComponent.bInheritMainViewCameraPostProcessSettings = bUsingMainViewCamera;
	}

	if (bLastSyncedMainViewCamera != bUsingMainViewCamera || LastSyncedCameraActor.Get() != ActiveCameraActor)
	{
		InCaptureComponent.bCameraCutThisFrame = true;
		bLastSyncedMainViewCamera = bUsingMainViewCamera;
		LastSyncedCameraActor = ActiveCameraActor;
	}
}

void UCompositeLayerSceneCapture::ApplySettings(UCompositeSceneCapture2DComponent& InCaptureComponent) const
{
	FPostProcessSettings& PostProcessSettings = InCaptureComponent.PostProcessSettings;

	switch (Settings)
	{
	case ECompositeSceneCaptureSettings::CustomRenderPass:
		InCaptureComponent.bRenderInMainRenderer = true;
		InCaptureComponent.CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
		break;

	case ECompositeSceneCaptureSettings::Performance:
		InCaptureComponent.bRenderInMainRenderer = false;
		InCaptureComponent.bUseRayTracingIfEnabled = false;
		InCaptureComponent.PostProcessBlendWeight = 1.0f;

		PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
		PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::None;
		PostProcessSettings.bOverride_ReflectionMethod = true;
		PostProcessSettings.ReflectionMethod = EReflectionMethod::None;
		PostProcessSettings.bOverride_LumenFinalGatherScreenTraces = false;
		PostProcessSettings.bOverride_LumenReflectionsScreenTraces = false;
		PostProcessSettings.bOverride_LumenRayLightingMode = false;
		PostProcessSettings.bOverride_LumenSurfaceCacheResolution = false;

		UE::Composite::Private::SetSceneCaptureShowFlagOverride(InCaptureComponent, TEXT("TemporalAA"), false);
		break;

	case ECompositeSceneCaptureSettings::Default:
		InCaptureComponent.bRenderInMainRenderer = false;
		InCaptureComponent.bUseRayTracingIfEnabled = true;
		InCaptureComponent.PostProcessBlendWeight = 1.0f;

		PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
		PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
		PostProcessSettings.bOverride_ReflectionMethod = true;
		PostProcessSettings.ReflectionMethod = EReflectionMethod::Lumen;
		PostProcessSettings.bOverride_LumenFinalGatherScreenTraces = true;
		PostProcessSettings.LumenFinalGatherScreenTraces = false;
		PostProcessSettings.bOverride_LumenReflectionsScreenTraces = true;
		PostProcessSettings.LumenReflectionsScreenTraces = false;
		PostProcessSettings.bOverride_LumenRayLightingMode = true;
		PostProcessSettings.LumenRayLightingMode = ELumenRayLightingModeOverride::HitLighting;
		PostProcessSettings.bOverride_LumenSurfaceCacheResolution = false;

		UE::Composite::Private::SetSceneCaptureShowFlagOverride(InCaptureComponent, TEXT("TemporalAA"), TOptional<bool>());
		break;

	case ECompositeSceneCaptureSettings::Cinematic:
		InCaptureComponent.bRenderInMainRenderer = false;
		InCaptureComponent.bUseRayTracingIfEnabled = true;
		InCaptureComponent.PostProcessBlendWeight = 1.0f;

		PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
		PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
		PostProcessSettings.bOverride_ReflectionMethod = true;
		PostProcessSettings.ReflectionMethod = EReflectionMethod::Lumen;
		PostProcessSettings.bOverride_LumenFinalGatherScreenTraces = true;
		PostProcessSettings.LumenFinalGatherScreenTraces = true;
		PostProcessSettings.bOverride_LumenReflectionsScreenTraces = true;
		PostProcessSettings.LumenReflectionsScreenTraces = true;
		PostProcessSettings.bOverride_LumenRayLightingMode = true;
		PostProcessSettings.LumenRayLightingMode = ELumenRayLightingModeOverride::HitLighting;
		PostProcessSettings.bOverride_LumenSurfaceCacheResolution = true;
		PostProcessSettings.LumenSurfaceCacheResolution = 1.0f;

		UE::Composite::Private::SetSceneCaptureShowFlagOverride(InCaptureComponent, TEXT("TemporalAA"), TOptional<bool>());
		break;

	case ECompositeSceneCaptureSettings::Custom:
	default:
		break;
	}

	// Enforce recursive-compositing guard regardless of ShowFlagSettings.
	InCaptureComponent.ShowFlags.AsMutable<FPrimitiveShowFlags>().SetAllowPrimitiveAlphaHoldout(false);
}
