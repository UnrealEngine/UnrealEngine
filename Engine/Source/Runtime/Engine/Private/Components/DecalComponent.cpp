// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DecalComponent.cpp: Decal component implementation.
=============================================================================*/

#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "SceneInterface.h"
#include "TimerManager.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneProxies/DeferredDecalProxy.h"
#include "SceneView.h"
#include "LocalVertexFactory.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MarkActorRenderStateDirtyTask.h"
#include "Decals/DecalDesc.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "Decals/DecalLifespan.h"
#include "PrimitiveSceneProxyDesc.h"
#include "PSOPrecache.h"
#include "StateStream/StateStreamPrimitiveUtils.h"

#if WITH_EDITOR
#include "Editor/IEditorAssetProvider.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Logging/MessageLog.h"
#include "Misc/MapErrors.h"
#include "Misc/UObjectToken.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(DecalComponent)

#define LOCTEXT_NAMESPACE "DecalComponent"

static TAutoConsoleVariable<float> CVarDecalFadeDurationScale(
	TEXT("r.Decal.FadeDurationScale"),
	1.0f,
	TEXT("Scales the per decal fade durations. Lower values shortens lifetime and fade duration. Default is 1.0f.")
	);

FDecalDesc::FDecalDesc(const UDecalComponent* InComponent)
{
	Component = InComponent;
	Bounds = InComponent->CalcBounds(InComponent->GetComponentTransform());
	TransformWithDecalScale = InComponent->GetTransformIncludingDecalSize();
	DecalColor = InComponent->DecalColor;
	FadeScreenSize = InComponent->FadeScreenSize;
	FadeDuration = InComponent->GetFadeDuration();
	FadeStartDelay = InComponent->GetFadeStartDelay();
	FadeInDuration = InComponent->GetFadeInDuration();
	FadeInStartDelay = InComponent->GetFadeInStartDelay();
	SortOrder = InComponent->SortOrder;
	OwnerObject = InComponent;
	bDrawInGame = InComponent->GetVisibleFlag() && !InComponent->bHiddenInGame;
	bDrawInEditor = InComponent->GetVisibleFlag();
	bOnlyOwnerSee = InComponent->bOnlyOwnerSee;
	bOwnerNoSee = InComponent->bOwnerNoSee;
	InitializationWorldTimeSeconds = InComponent->GetWorld() ? InComponent->GetWorld()->GetTimeSeconds() : 0.0f;

	DecalMaterial = [InComponent]
	{
		if(UMaterialInterface* ComponentMaterial = InComponent->GetDecalMaterial())
		{
			const UMaterial* BaseMaterial = ComponentMaterial->GetMaterial();
			if (BaseMaterial->MaterialDomain == MD_DeferredDecal)
			{
				return ComponentMaterial;
			}
		}

		return Cast<UMaterialInterface>(UMaterial::GetDefaultMaterial(MD_DeferredDecal));
	}();

#if WITH_EDITOR
	// We don't want to fade when we're editing, only in Simulate/PIE/Game
	bShouldFade = (!GIsEditor || (InComponent->GetWorld() && InComponent->GetWorld()->IsPlayInEditor()));
#endif

	if (InComponent->GetOwner())
	{
		bDrawInGame &= !(InComponent->GetOwner()->IsHidden());
#if WITH_EDITOR
		bDrawInEditor &= !InComponent->GetOwner()->IsHiddenEd();
#endif

		if (bOnlyOwnerSee || bOwnerNoSee)
		{
			for (const AActor* CurrentOwner = InComponent->GetOwner(); CurrentOwner; CurrentOwner = CurrentOwner->GetOwner())
			{
				ActorOwners.Add(CurrentOwner->GetUniqueID());
			}
		}
	}
}

UDecalComponent::UDecalComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, FadeScreenSize(0.01f)
	, FadeStartDelay(0.0f)
	, FadeDuration(0.0f)
	, bDestroyOwnerAfterFade(true)
	, DecalSize(128.0f, 256.0f, 256.0f)
{
}

void UDecalComponent::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (Ar.UEVer() < VER_UE4_DECAL_SIZE)
	{
		DecalSize = FVector(1.0f, 1.0f, 1.0f);
	}
}

bool UDecalComponent::IsPostLoadThreadSafe() const
{
	return true;
}

#if WITH_EDITOR
bool UDecalComponent::GetMaterialPropertyPath(int32 ElementIndex, UObject*& OutOwner, FString& OutPropertyPath, FProperty*& OutProperty)
{
	if(ElementIndex == 0)
	{
		OutOwner = this;
		OutPropertyPath = GET_MEMBER_NAME_STRING_CHECKED(UDecalComponent, DecalMaterial);
		OutProperty = UDecalComponent::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UDecalComponent, DecalMaterial));
		return true;
	}

	return false;
}
#endif // WITH_EDITOR

void UDecalComponent::SetLifeSpan(const float LifeSpan)
{
	UE::Decal::Lifespan::SetTimer(*GetWorld(), TimerHandle_DestroyDecalComponent, LifeSpan, FTimerDelegate::CreateUObject(this, &UDecalComponent::LifeSpanCallback));
}

void UDecalComponent::LifeSpanCallback()
{
	DestroyComponent();

	if (UE::Decal::Lifespan::ShouldDestroyOwnerAfterFade(bDestroyOwnerAfterFade, FadeStartDelay, FadeDuration))
	{
		if (AActor* Owner = GetOwner())
		{
			Owner->Destroy();
		}
	}
}

float UDecalComponent::GetFadeStartDelay() const
{
	return FadeStartDelay;
}

float UDecalComponent::GetFadeDuration() const
{
	return FadeDuration;
}

float UDecalComponent::GetFadeInDuration() const
{
	return FadeInDuration;
}

float UDecalComponent::GetFadeInStartDelay() const
{
	return FadeInStartDelay;
}

void UDecalComponent::SetFadeOut(float StartDelay, float Duration, bool DestroyOwnerAfterFade /*= true*/)
{
	float FadeDurationScale = CVarDecalFadeDurationScale.GetValueOnGameThread();
	FadeDurationScale = (FadeDurationScale <= UE_SMALL_NUMBER) ? 0.0f : FadeDurationScale;

	FadeStartDelay = StartDelay * FadeDurationScale;
	FadeDuration = Duration * FadeDurationScale;
	bDestroyOwnerAfterFade = DestroyOwnerAfterFade;

	SetLifeSpan(FadeStartDelay + FadeDuration);

	if (SceneData.SceneProxy != nullptr)
	{
		RestartDecalPrimitiveFadeOut(GetWorld()->Scene);
	}
	else
	{
		MarkRenderStateDirty();
	}
}

void UDecalComponent::SetFadeIn(float StartDelay, float Duration)
{
	FadeInStartDelay = StartDelay;
	FadeInDuration = Duration;

	if (SceneData.SceneProxy != nullptr)
	{
		RestartDecalPrimitiveFadeIn(GetWorld()->Scene);
	}
	else
	{
		MarkRenderStateDirty();
	}
}

void UDecalComponent::SetFadeScreenSize(float NewFadeScreenSize)
{
	FadeScreenSize = NewFadeScreenSize;

	// The fade screen size is in the per-instance payload extension of the decal primitive, update it in place.
	if (SceneData.SceneProxy != nullptr)
	{
		UpdateDecalPrimitiveValues(GetWorld()->Scene);
	}
	else
	{
		MarkRenderStateDirty();
	}
}


void UDecalComponent::SetSortOrder(int32 Value)
{
	SortOrder = Value;

	MarkRenderStateDirty();
}

void UDecalComponent::SetDecalColor(const FLinearColor& InColor)
{
	DecalColor = InColor;

	// The decal colour is in the per-instance payload extension of the decal primitive, update it in place.
	if (SceneData.SceneProxy != nullptr)
	{
		UpdateDecalPrimitiveValues(GetWorld()->Scene);
	}
	else
	{
		MarkRenderStateDirty();
	}
}

void UDecalComponent::SetOwnerNoSee(bool bNewOwnerNoSee)
{
	if (bOwnerNoSee != bNewOwnerNoSee)
	{
		bOwnerNoSee = bNewOwnerNoSee;
		MarkRenderStateDirty();
	}
}

void UDecalComponent::SetOnlyOwnerSee(bool bNewOnlyOwnerSee)
{
	if (bOnlyOwnerSee != bNewOnlyOwnerSee)
	{
		bOnlyOwnerSee = bNewOnlyOwnerSee;
		MarkRenderStateDirty();
	}
}

void UDecalComponent::SetDecalMaterial(class UMaterialInterface* NewDecalMaterial)
{
	DecalMaterial = NewDecalMaterial;

	PrecachePSOs();

	MarkRenderStateDirty();	
}

void UDecalComponent::PostLoad()
{
	Super::PostLoad();

	PrecachePSOs();
}

void UDecalComponent::PrecachePSOs()
{
#if UE_WITH_PSO_PRECACHING
	if (!FApp::CanEverRender() || !IsComponentPSOPrecachingEnabled())
	{
		return;
	}

	if (DecalMaterial && !DecalMaterial->HasAnyFlags(RF_NeedPostLoad))
	{
		PSOPrecacheComponentData.Reset();

		FPSOPrecacheParams PSOPrecacheParams;		
		FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;		
		VertexFactoryDataList.Add(FDecalSceneProxy::GetBoxPSOPrecacheVertexFactoryData());

		// Immediately create at high priority and thus doesn't need boosting anymore
		TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
		FGraphEventArray PSOPrecacheCompileEvents = DecalMaterial->PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);
		
		// Request recreate of the render state when the PSO compilation is ready (if we want to delay proxy creation)
		auto Callback = [this]()
		{
			MarkRenderStateDirty();
		};
		PSOPrecacheComponentData.SetMaterialPSOPrecacheData(this, MaterialPSOPrecacheRequestIDs, PSOPrecacheCompileEvents, Callback);
	}
#endif
}

void UDecalComponent::PushSelectionToProxy()
{
	// The decal's proxy does not actually need to know if the decal is selected or not, so there is nothing to do here.
	// This function has been marked as deprecated and can eventually be removed.
}

class UMaterialInterface* UDecalComponent::GetDecalMaterial() const
{
	return DecalMaterial;
}

class UMaterialInstanceDynamic* UDecalComponent::CreateDynamicMaterialInstance()
{
	UMaterialInterface* CurrentMaterial = DecalMaterial;
	
	// If we already set a MID, then we need to create based on its parent.
	if (UMaterialInstanceDynamic* CurrentMaterialMID = Cast<UMaterialInstanceDynamic>(CurrentMaterial))
	{
		CurrentMaterial = CurrentMaterialMID->Parent;
	}

	// Create the MID
	UMaterialInstanceDynamic* NewMaterialInstance = UMaterialInstanceDynamic::Create(CurrentMaterial, this);

	// Assign the MID
	SetDecalMaterial(NewMaterialInstance);

	return NewMaterialInstance;
}

void UDecalComponent::GetUsedMaterials( TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials ) const
{
	OutMaterials.Add(GetDecalMaterial());
}


PRAGMA_DISABLE_DEPRECATION_WARNINGS
FDeferredDecalProxy* UDecalComponent::CreateSceneProxy()
{
	ensureMsgf(false, TEXT("UDecalComponent::CreateSceneProxy is deprecated and not drawn, decals render through CreateDecalSceneProxy."));
	return new FDeferredDecalProxy(this);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FDecalSceneProxy* UDecalComponent::CreateDecalSceneProxy()
{
	LLM_SCOPE(ELLMTag::SceneRender);

#if UE_WITH_PSO_PRECACHING
	if (PSOPrecacheComponentData.IsPSOPrecaching() && GetPSOPrecacheProxyCreationStrategy() != EPSOPrecacheProxyCreationStrategy::AlwaysCreate)
	{
		return nullptr;
	}
#endif // UE_WITH_PSO_PRECACHING

	FSceneInterface* Scene = GetScene();
	if (!Scene)
	{
		return nullptr;
	}

	FDecalDesc DecalDesc(this);

	// Fade constants come from the component (render state creation time, SetFadeOut, SetFadeIn).
	DecalDesc.bShouldFade = false;

	FDecalPrimitiveSceneProxyDesc ProxyDesc;
	FDecalSceneProxy::InitProxyDesc(DecalDesc, ProxyDesc);
	// The decal desc already swapped in the default decal material for a non decal one, the proxy reports the assigned one.
	ProxyDesc.AssignedDecalMaterial = GetDecalMaterial();
	ProxyDesc.SingleInstance = MakeDecalInstance();

	ProxyDesc.Component = this;
	ProxyDesc.Owner = GetOwner();
	ProxyDesc.World = GetWorld();
	ProxyDesc.Scene = Scene;
	ProxyDesc.FeatureLevel = Scene->GetFeatureLevel();
	ProxyDesc.ComponentId = SceneData.PrimitiveSceneId;
	ProxyDesc.PrimitiveComponentInterface = GetPrimitiveComponentInterface();
	ProxyDesc.StatId = GetStatID(true);
	ProxyDesc.bIsOwnerEditorOnly = GetOwner() ? GetOwner()->IsEditorOnly() : false;

	return new FDecalSceneProxy(ProxyDesc, DecalDesc);
}

bool UDecalComponent::ShouldFade() const
{
#if WITH_EDITOR
	// We don't want to fade when we're editing, only in Simulate/PIE/Game
	return !GIsEditor || (GetWorld() && GetWorld()->IsPlayInEditor());
#else
	return true;
#endif
}

FDecalInstance UDecalComponent::MakeDecalInstance() const
{
	FDecalInstance Instance;
	Instance.Color = DecalColor;
	Instance.FadeScreenSize = FadeScreenSize;
	Instance.LifetimeFade = GetPrimitiveLifetimeFade();
	return Instance;
}

FDecalLifetimeFade UDecalComponent::GetPrimitiveLifetimeFade() const
{
	FDecalLifetimeFade LifetimeFade;
	LifetimeFade.SpawnTime = LifetimeFadeSpawnTime;
	LifetimeFade.FadeOutStartDelay = LifetimeFadeTimings.X;
	LifetimeFade.FadeOutDuration = LifetimeFadeTimings.Y;
	LifetimeFade.FadeInStartDelay = LifetimeFadeTimings.Z;
	LifetimeFade.FadeInDuration = LifetimeFadeTimings.W;
	return LifetimeFade;
}

void UDecalComponent::SetPrimitiveLifetimeFade(FDecalLifetimeFade const& InLifetimeFade)
{
	LifetimeFadeSpawnTime = InLifetimeFade.SpawnTime;
	LifetimeFadeTimings = FVector4f(InLifetimeFade.FadeOutStartDelay, InLifetimeFade.FadeOutDuration, InLifetimeFade.FadeInStartDelay, InLifetimeFade.FadeInDuration);
}

void UDecalComponent::UpdatePrimitiveSceneDesc()
{
	const FTransform TransformWithDecalSize = GetTransformIncludingDecalSize();

	PrimitiveSceneDesc.ProxyDesc = nullptr;
	PrimitiveSceneDesc.PrimitiveComponentInterface = GetPrimitiveComponentInterface();
	PrimitiveSceneDesc.PrimitiveSceneData = &SceneData;
	PrimitiveSceneDesc.Mobility = EComponentMobility::Movable;
	// Not the cached Bounds: DecalSize may have changed without a bounds update, and bUseAttachParentBound replaces them.
	PrimitiveSceneDesc.Bounds = CalcBounds(GetComponentTransform());
	PrimitiveSceneDesc.LocalBounds = FDecalSceneProxy::GetUnitBoxLocalBounds();
	PrimitiveSceneDesc.RenderMatrix = TransformWithDecalSize.ToMatrixWithScale();
	PrimitiveSceneDesc.AttachmentRootPosition = GetOwner() ? GetOwner()->GetActorLocation() : GetComponentLocation();
	PrimitiveSceneDesc.PrimitiveUObject = this;
	PrimitiveSceneDesc.World = GetWorld();
	PrimitiveSceneDesc.bIsUnreachable = IsUnreachable();
}

void UDecalComponent::AddDecalPrimitive(FSceneInterface* InScene)
{
	if (!InScene || SceneData.SceneProxy)
	{
		return;
	}

	SetPrimitiveLifetimeFade(ShouldFade()
		? FDecalLifetimeFade::Make(GetWorld()->GetTimeSeconds(), GetFadeDuration(), GetFadeStartDelay(), GetFadeInDuration(), GetFadeInStartDelay())
		: FDecalLifetimeFade());

	UpdatePrimitiveSceneDesc();
	bSentNegativeDeterminant = PrimitiveSceneDesc.RenderMatrix.Determinant() < 0.0f;

	// The scene creates the proxy through IPrimitiveComponent::CreateSceneProxy.
	UE::StateStream::Primitive::CreateSceneProxy(InScene->GetWorld(), &PrimitiveSceneDesc);
}

void UDecalComponent::RemoveDecalPrimitive(FSceneInterface* InScene)
{
	if (!InScene || !SceneData.SceneProxy)
	{
		return;
	}

	UE::StateStream::Primitive::ReleaseSceneProxy(&PrimitiveSceneDesc);
}

void UDecalComponent::UpdateDecalPrimitiveTransform(FSceneInterface* InScene)
{
	if (!InScene || !SceneData.SceneProxy)
	{
		return;
	}

	UpdatePrimitiveSceneDesc();

	// The cull mode of the cached draw commands depends on the sign of the determinant, recreate the primitive on a flip.
	// Recreate it now instead of mark dirty since this runs inside the end of frame update (SendRenderTransform_Concurrent).
	const bool bNegativeDeterminant = PrimitiveSceneDesc.RenderMatrix.Determinant() < 0.0f;
	if (bNegativeDeterminant != bSentNegativeDeterminant)
	{
		// The new primitive continues the running lifetime fade, the destruction timer is not restarted either.
		const FDecalLifetimeFade LifetimeFade = GetPrimitiveLifetimeFade();
		RecreateRenderState_Concurrent();
		SetPrimitiveLifetimeFade(LifetimeFade);
		UpdateDecalPrimitiveValues(InScene);
		return;
	}

	UE::StateStream::Primitive::UpdatePrimitiveTransform(*InScene, &PrimitiveSceneDesc);
}

void UDecalComponent::UpdateDecalPrimitiveValues(FSceneInterface* InScene)
{
	if (!InScene || !SceneData.SceneProxy)
	{
		return;
	}

	// The instance update sends the bounds of the primitive desc, refresh them in case the component moved since the last
	// transform update.
	PrimitiveSceneDesc.Bounds = CalcBounds(GetComponentTransform());

	// The decal values live in the instance payload extension of the primitive, updated in place.
	TArray<FDecalInstance> Instances;
	Instances.Add(MakeDecalInstance());
	FDecalSceneProxy::UpdateInstances(*InScene, PrimitiveSceneDesc, 0, MoveTemp(Instances));
}

void UDecalComponent::RestartDecalPrimitiveFadeOut(FSceneInterface* InScene)
{
	if (!InScene || !SceneData.SceneProxy || !GetWorld())
	{
		return;
	}

	// Restart the fade out from the current time, keep the fade in.
	FDecalLifetimeFade LifetimeFade = GetPrimitiveLifetimeFade();
	LifetimeFade.Rebase(GetWorld()->GetTimeSeconds());
	LifetimeFade.FadeOutStartDelay = FadeDuration > 0.0f ? FadeStartDelay : 0.0f;
	LifetimeFade.FadeOutDuration = FMath::Max(FadeDuration, 0.0f);
	SetPrimitiveLifetimeFade(LifetimeFade);
	UpdateDecalPrimitiveValues(InScene);
}

void UDecalComponent::RestartDecalPrimitiveFadeIn(FSceneInterface* InScene)
{
	if (!InScene || !SceneData.SceneProxy || !GetWorld())
	{
		return;
	}

	// Restart the fade in from the current time, keep the fade out.
	FDecalLifetimeFade LifetimeFade = GetPrimitiveLifetimeFade();
	LifetimeFade.Rebase(GetWorld()->GetTimeSeconds());
	LifetimeFade.FadeInStartDelay = FadeInDuration > 0.0f ? FadeInStartDelay : 0.0f;
	LifetimeFade.FadeInDuration = FMath::Max(FadeInDuration, 0.0f);
	SetPrimitiveLifetimeFade(LifetimeFade);
	UpdateDecalPrimitiveValues(InScene);
}

void UDecalComponent::BeginDestroy()
{
	Super::BeginDestroy();

	// Use a fence to keep track of when the rendering thread executes the decal primitive removal.
	DetachFence.BeginFence();
}

bool UDecalComponent::IsReadyForFinishDestroy()
{
	// Don't allow the decal component to be destroyed until its primitive has been removed from the scene.
	return Super::IsReadyForFinishDestroy() && DetachFence.IsFenceComplete();
}

FBoxSphereBounds UDecalComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return FBoxSphereBounds(FVector(0, 0, 0), DecalSize, DecalSize.Size()).TransformBy(LocalToWorld);
}

void UDecalComponent::OnRegister()
{
	Super::OnRegister();

#if WITH_EDITOR
	if (DecalMaterial && DecalMaterial->GetMaterial()->MaterialDomain != MD_DeferredDecal && GetEditorAssetProvider())
	{
		static TWeakPtr<class SNotificationItem> NotificationHandle;
		if (!NotificationHandle.IsValid())
		{
			FNotificationInfo Info(LOCTEXT("DecalMaterial_Notify", "Decal Material must use Deferred Decal Material Domain."));
			Info.bFireAndForget = true;
			Info.ExpireDuration = 8.0f;
			Info.SubText = FText::Format(
				LOCTEXT("DecalMaterial_NotifySubtext", "Decal materials must use the Deferred Decal Material Domain.\nEither select a valid material for {0} or open the current material and select the Deferred Decal Material Domain."), 
				FText::FromString(GetOwner()->GetActorNameOrLabel()));
			Info.HyperlinkText = FText::Format(
				LOCTEXT("DecalMaterial_Hyperlink", "Open {0}"), 
				FText::FromString(DecalMaterial->GetName()));
			Info.Hyperlink = FSimpleDelegate::CreateWeakLambda(this, [this]
				{
					GetEditorAssetProvider()->OpenEditorForAsset(DecalMaterial);
				});

			NotificationHandle = FSlateNotificationManager::Get().AddNotification(Info);
		}
	}
#endif
}

void UDecalComponent::BeginPlay()
{
	Super::BeginPlay();

	SetLifeSpan(UE::Decal::Lifespan::Get(FadeStartDelay, FadeDuration));
}

void UDecalComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
	Super::CreateRenderState_Concurrent(Context);

	// Mimics UPrimitiveComponent's visibility logic, although without the UPrimitiveCompoent visibility flags
	if ( ShouldComponentAddToScene() && ShouldRender() )
	{
		AddDecalPrimitive(GetWorld()->Scene);
	}
}

void UDecalComponent::SendRenderTransform_Concurrent()
{	
	//If Decal isn't hidden update its transform.
	if ( ShouldComponentAddToScene() && ShouldRender() )
	{
		UpdateDecalPrimitiveTransform(GetWorld()->Scene);
	}

	Super::SendRenderTransform_Concurrent();
}

const UObject* UDecalComponent::AdditionalStatObject() const
{
	return DecalMaterial;
}

void UDecalComponent::DestroyRenderState_Concurrent()
{
	Super::DestroyRenderState_Concurrent();
	RemoveDecalPrimitive(GetWorld()->Scene);
}

#if WITH_EDITOR

void UDecalComponent::CheckForErrors()
{
	Super::CheckForErrors();

	if (DecalMaterial && DecalMaterial->GetMaterial()->MaterialDomain != MD_DeferredDecal)
	{
		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("ComponentName"), FText::FromString(GetName()));
		Arguments.Add(TEXT("OwnerName"), FText::FromString(GetNameSafe(GetOwner())));

		FMessageLog("MapCheck").Warning()
			->AddToken(FUObjectToken::Create(this))
			->AddToken(FTextToken::Create(FText::Format(LOCTEXT("DecalMaterial_MapCheck", "{ComponentName}::{OwnerName} has a DecalMaterial that doesn't use the Deferred Decal Material Domain."), Arguments)));
	}
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
