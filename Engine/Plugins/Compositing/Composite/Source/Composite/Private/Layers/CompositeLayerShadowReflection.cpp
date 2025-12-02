// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerShadowReflection.h"

#include "CompositeActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "CompositeModule.h"
#include "CompositeRenderTargetPool.h"
#include "Containers/StaticArray.h"

UCompositeLayerShadowReflection::UCompositeLayerShadowReflection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Operation = ECompositeCoreMergeOp::Multiply;

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		constexpr bool bEnabled = true;
		RegisterEndOfFrameUpdate(bEnabled);
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
UCompositeLayerShadowReflection::~UCompositeLayerShadowReflection() = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UCompositeLayerShadowReflection::OnRemoved(ACompositeActor* LastOwner)
{
	// Note: We don't use IsValid(..) since destruction should proceed even if the actor is pending kill.
	if (LastOwner != nullptr)
	{
		LastOwner->DestroySceneCaptures(this);
	}

	SetHiddenPrimitiveState(false);
}

void UCompositeLayerShadowReflection::PostLoad()
{
	Super::PostLoad();

	if (IsEnabled() && !Actors.IsEmpty())
	{
		SetHiddenPrimitiveState(true);
	}
}

void UCompositeLayerShadowReflection::BeginDestroy()
{
	Super::BeginDestroy();

	OnRemoved(GetTypedOuter<ACompositeActor>()); // Redundant remove call for safety
}

#if WITH_EDITOR
void UCompositeLayerShadowReflection::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

	if (!PropertyAboutToChange)
	{
		return;
	}

	const FName PropertyName = PropertyAboutToChange->GetFName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		// Pre-actively remove hidden state in case actors are removed
		SetHiddenPrimitiveState(false);
	}
}

void UCompositeLayerShadowReflection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Actors))
	{
		SetActors(MoveTemp(Actors));
	}
}

void UCompositeLayerShadowReflection::PreEditUndo()
{
	Super::PreEditUndo();

	// Pre-actively remove hidden state in case undo empties actors
	SetHiddenPrimitiveState(false);
}

void UCompositeLayerShadowReflection::PostEditUndo()
{
	Super::PostEditUndo();

	SetActors(MoveTemp(Actors));
}
#endif

void UCompositeLayerShadowReflection::OnEndOfFrameUpdate(UWorld* InWorld)
{
	/**
	* In order to retain the ability to reference actors in sublevels, we prefer using weak pointer components on scene captures. However,
	* primitive components may often be recreated (see RerunConstructionScripts(), FStaticMeshComponentRecreateRenderStateContext, dynamic
	* text primitives, etc). To prevent issues with destroyed primitives disappearing in our scene captures, we re-register them every frame.
	*/
	if (CachedSceneCaptures[1].IsValid())
	{
		UpdateSceneCaptureComponents(*CachedSceneCaptures[1], Actors);
	}
}

bool UCompositeLayerShadowReflection::GetProxy(FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return false;
	}

	CachedSceneCaptures = FindOrCreateSceneCapturePair(*CompositeActor);

	// Cached scene captures are now expected to be valid, early out if not.
	if (!ensure(CachedSceneCaptures[0].IsValid() && CachedSceneCaptures[1].IsValid()))
	{
		return false;
	}

	FMergePassProxy* DivisionProxy = nullptr;

	{
		FPassInputDeclArray Inputs;
		Inputs.SetNum(2);

		static const TCHAR* DebugNames[] =
		{
			TEXT("CompositeShadowReflectionCGTex"),
			TEXT("CompositeShadowReflectionNoCGTex"),
		};

		for (int32 Index = 0; Index < 2; ++Index)
		{
			UCompositeShadowReflectionCatcherComponent* Component = CachedSceneCaptures[Index].Get();
			FCompositeRenderTargetPool::Get().ConditionalAcquireTarget(Component, Component->TextureTarget, GetRenderResolution());

			FResourceMetadata Metadata = {};
			Metadata.bInvertedAlpha = true;
			Metadata.bDistorted = Component->ShowFlags.LensDistortion;
			Metadata.DebugName = DebugNames[Index];
			const ResourceId TexId = InContext.FindOrCreateExternalTexture(Component->TextureTarget, Metadata);

			Inputs[Index].Set<FPassExternalResourceDesc>({ TexId });
		}

		DivisionProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), ECompositeCoreMergeOp::Divide, TEXT("ShadowRefl Div"), ELensDistortionHandling::Disabled);
	}

	FPassInputDeclArray Inputs;
	Inputs.SetNum(FixedNumLayerInputs);
	Inputs[0].Set<const FCompositeCorePassProxy*>(DivisionProxy);
	Inputs[1] = GetDefaultSecondInput(InContext);

	OutProxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs), GetMergeOperation(InContext), TEXT("ShadowRefl Mul"));
	return true;
}

const TArray<TSoftObjectPtr<AActor>> UCompositeLayerShadowReflection::GetActors() const
{
	return Actors;
}

void UCompositeLayerShadowReflection::SetActors(TArray<TSoftObjectPtr<AActor>> InActors)
{
	// First, we make sure primitive hidden state is removed
	SetHiddenPrimitiveState(false);

	Actors = MoveTemp(InActors);

	if (IsEnabled() && !Actors.IsEmpty())
	{
		SetHiddenPrimitiveState(true);
	}

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return;
	}

	if (!CachedSceneCaptures[0].IsValid() || !CachedSceneCaptures[1].IsValid())
	{
		CachedSceneCaptures = FindOrCreateSceneCapturePair(*CompositeActor);
	}

	// Early exit if the cached scene captures are not valid
	if (!ensure(CachedSceneCaptures[0].IsValid() && CachedSceneCaptures[1].IsValid()))
	{
		return;
	}

	// First, we empty hidden actors since our previous logic used them
	CachedSceneCaptures[1]->HiddenActors.Empty();

	UpdateSceneCaptureComponents(*CachedSceneCaptures[1], Actors);
}

void UCompositeLayerShadowReflection::SetEnabled(bool bInEnabled)
{
	Super::SetEnabled(bInEnabled);

	SetHiddenPrimitiveState(bInEnabled && !Actors.IsEmpty());
}

void UCompositeLayerShadowReflection::UpdatePrimitiveVisibilityState(
	bool bInHiddenInSceneCapture,
	bool bInAffectIndirectLightingWhileHidden,
	bool bInCastHiddenShadow) const
{
	for (const TSoftObjectPtr<AActor>& Actor : Actors)
	{
		if (Actor.IsValid())
		{
			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component))
				{
					bool bUpdatedComponent = false;

					if (PrimitiveComponent->bHiddenInSceneCapture != bInHiddenInSceneCapture)
					{
						PrimitiveComponent->SetHiddenInSceneCapture(bInHiddenInSceneCapture);
						bUpdatedComponent = true;
					}

					if (PrimitiveComponent->bAffectIndirectLightingWhileHidden != bInAffectIndirectLightingWhileHidden)
					{
						PrimitiveComponent->SetAffectIndirectLightingWhileHidden(bInAffectIndirectLightingWhileHidden);
						bUpdatedComponent = true;
					}

					if (PrimitiveComponent->bCastHiddenShadow != bInCastHiddenShadow)
					{
						PrimitiveComponent->SetCastHiddenShadow(bInCastHiddenShadow);
						bUpdatedComponent = true;
					}

					if (bUpdatedComponent)
					{
						PrimitiveComponent->Modify();
					}
				}
			}
		}
	}
}

void UCompositeLayerShadowReflection::SetHiddenPrimitiveState(bool bInHiddenInSceneCapture) const
{
	//* Note: We aim to expose megalights screen traces as an PPV setting, in which case the cvar could be removed. */

	const TCHAR* MegaLightsSceenTracesName = TEXT("r.MegaLights.ScreenTraces");
	const TCHAR* LumenShortRangeAOHWRTName = TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO.HardwareRayTracing");

	IConsoleVariable* MegaLightsSceenTracesCVar = IConsoleManager::Get().FindConsoleVariable(MegaLightsSceenTracesName);
	IConsoleVariable* LumenShortRangeAOHWRTCVar = IConsoleManager::Get().FindConsoleVariable(LumenShortRangeAOHWRTName);

	static TSortedMap<FString, int32> CachedConsoleVariables;
	static TSet<const UCompositeLayerShadowReflection*> ActiveHiddenStateLayers;

	if (bInHiddenInSceneCapture)
	{
		constexpr bool bHiddenInSceneCapture = true;
		constexpr bool bAffectIndirectLightingWhileHidden = true;
		constexpr bool bCastHiddenShadow = true;
		UpdatePrimitiveVisibilityState(bHiddenInSceneCapture, bAffectIndirectLightingWhileHidden, bCastHiddenShadow);

		if (ActiveHiddenStateLayers.IsEmpty())
		{
			if (MegaLightsSceenTracesCVar != nullptr)
			{
				CachedConsoleVariables.FindOrAdd(MegaLightsSceenTracesName) = MegaLightsSceenTracesCVar->GetInt();
				MegaLightsSceenTracesCVar->Set(0);

				UE_LOG(LogComposite, Display, TEXT("Applying '%s = %d' override for shadow/reflection layer."), MegaLightsSceenTracesName, MegaLightsSceenTracesCVar->GetInt());
			}

			if (LumenShortRangeAOHWRTCVar != nullptr)
			{
				CachedConsoleVariables.FindOrAdd(LumenShortRangeAOHWRTName) = LumenShortRangeAOHWRTCVar->GetInt();
				LumenShortRangeAOHWRTCVar->Set(1);

				UE_LOG(LogComposite, Display, TEXT("Applying '%s = %d' override for shadow/reflection layer."), LumenShortRangeAOHWRTName, LumenShortRangeAOHWRTCVar->GetInt());
			}
		}

		ActiveHiddenStateLayers.Add(this);
	}
	else
	{
		// Restore to class default
		UPrimitiveComponent* CDO = UPrimitiveComponent::StaticClass()->GetDefaultObject<UPrimitiveComponent>();

		UpdatePrimitiveVisibilityState(CDO->bHiddenInSceneCapture, CDO->bAffectIndirectLightingWhileHidden, CDO->bCastHiddenShadow);

		const int32 NumRemoved = ActiveHiddenStateLayers.Remove(this);

		if (NumRemoved > 0 && ActiveHiddenStateLayers.IsEmpty())
		{
			int32 PreviousValue = -1;
			if (MegaLightsSceenTracesCVar && CachedConsoleVariables.RemoveAndCopyValue(MegaLightsSceenTracesName, PreviousValue))
			{
				MegaLightsSceenTracesCVar->Set(PreviousValue);

				UE_LOG(LogComposite, Display, TEXT("Removing shadow/reflection layer override, revert to '%s = %d'."), MegaLightsSceenTracesName, MegaLightsSceenTracesCVar->GetInt());
			}

			if (LumenShortRangeAOHWRTCVar && CachedConsoleVariables.RemoveAndCopyValue(LumenShortRangeAOHWRTName, PreviousValue))
			{
				LumenShortRangeAOHWRTCVar->Set(PreviousValue);

				UE_LOG(LogComposite, Display, TEXT("Removing shadow/reflection layer override, revert to '%s = %d'."), LumenShortRangeAOHWRTName, LumenShortRangeAOHWRTCVar->GetInt());
			}
		}
	}
}

TStaticArray<TWeakObjectPtr<UCompositeShadowReflectionCatcherComponent>, 2> UCompositeLayerShadowReflection::FindOrCreateSceneCapturePair(ACompositeActor& InOuter) const
{
	return {
		InOuter.FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 0, FName("ShadowReflectionCatcher_CG")),
		InOuter.FindOrCreateSceneCapture<UCompositeShadowReflectionCatcherComponent>(this, 1, FName("ShadowReflectionCatcher_NoCG"))
	};
}

