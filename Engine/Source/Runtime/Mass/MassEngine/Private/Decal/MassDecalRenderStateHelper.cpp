// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decal/MassDecalRenderStateHelper.h"

#include "Decal/MassDecalUpdateContext.h"
#include "Decal/MassEngineDecalFragments.h"
#include "Decal/MassEngineDecalUtils.h"
#include "Decals/DecalBatching.h"
#include "Decals/DecalDesc.h"
#include "Engine/World.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassCreateRenderStateContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassUpdateRenderStateContext.h"
#include "Misc/App.h"
#include "SceneInterface.h"
#include "SceneProxies/DecalSceneProxy.h"

#if WITH_EDITOR
#include "ObjectCacheEventSink.h"
#include "Streaming/RenderAssetOwnerStreamingState.h"
#endif // WITH_EDITOR


namespace UE::MassEngine::Decal::Private
{
	/**
	 * The values of the decal of a single-instance primitive, as it was built from Desc.
	 * Keep in step with the SingleInstance fill of FDecalSceneProxy::InitProxyDesc, a value missed here is reset by the next update.
	 */
	static FDecalInstance MakeDecalValues(const FDecalDesc& Desc)
	{
		FDecalInstance Values;
		Values.Color = Desc.DecalColor;
		Values.FadeScreenSize = Desc.FadeScreenSize;
		if (Desc.bShouldFade)
		{
			Values.LifetimeFade = FDecalLifetimeFade::Make(Desc.InitializationWorldTimeSeconds, Desc.FadeDuration, Desc.FadeStartDelay, Desc.FadeInDuration, Desc.FadeInStartDelay);
		}
		return Values;
	}
}

#if WITH_EDITOR
/**
 * IPrimitiveComponent of the decal primitive of one Mass decal. As for the Mass mesh primitives, the editor's material to
 * primitive lookup knows it through the scene proxy only, it is not an enumerable implementer.
 */
class FMassDecalRenderStateHelper::FPrimitiveComponent final : public FDecalPrimitiveOwnerComponent
{
public:
	explicit FPrimitiveComponent(FMassDecalRenderStateHelper& InHelper)
		: Helper(InHelper)
	{
	}

	/** Drops the material mapping of the primitive that was just removed, as the mesh primitives do. */
	void NotifyRenderStateChanged()
	{
		FObjectCacheEventSink::NotifyRenderStateChanged_Concurrent(this);
	}

	//~ Begin IPrimitiveComponent interface
	virtual bool IsRenderStateCreated() const override
	{
		return Helper.IsRenderStateCreated();
	}

	virtual bool IsRenderStateDirty() const override
	{
		return false;
	}

	virtual bool ShouldCreateRenderState() const override
	{
		return Helper.ShouldCreateRenderState();
	}

	virtual bool IsRegistered() const override
	{
		return true;
	}

	virtual bool IsUnreachable() const override
	{
		const UObject* Owner = Helper.GetEntityManager().GetOwner();
		return !Owner || Owner->IsUnreachable();
	}

	virtual UWorld* GetWorld() const override
	{
		return Helper.GetWorld();
	}

	virtual FSceneInterface* GetScene() const override
	{
		return Helper.Primitive ? Helper.Primitive->GetScene() : Helper.GetScene();
	}

	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const override
	{
		// The assigned material, as UDecalComponent reports it.
		if (Helper.Primitive && Helper.Desc.DecalMaterial)
		{
			OutMaterials.Add(Helper.Desc.DecalMaterial);
		}
	}

	virtual void MarkRenderStateDirty() override
	{
		// As the Mass mesh primitives: the primitive goes now, the create pass rebuilds it.
		Helper.InvalidateRenderState(nullptr);
	}

	virtual void DestroyRenderState() override
	{
		// An engine sweep that takes the primitive down may not bring it back, so it goes through the invalidation.
		MarkRenderStateDirty();
	}

	virtual void CreateRenderState(FRegisterComponentContext* Context) override
	{
		// The create pass creates the primitive.
	}

	virtual void PrecachePSOs() override
	{
	}

	virtual FString GetName() const override
	{
		return GetNameSafe(Helper.GetEntityManager().GetOwner());
	}

	virtual FString GetFullName() const override
	{
		return GetFullNameSafe(Helper.GetEntityManager().GetOwner());
	}

	virtual FTransform GetTransform() const override
	{
		return Helper.Desc.TransformWithDecalScale;
	}

	virtual const FBoxSphereBounds& GetBounds() const override
	{
		return Helper.Desc.Bounds;
	}

	virtual UObject* GetUObject() override
	{
		return Helper.GetEntityManager().GetOwner();
	}

	virtual const UObject* GetUObject() const override
	{
		return Helper.GetEntityManager().GetOwner();
	}

	virtual UObject* GetOwner() const override
	{
		return Helper.GetEntityManager().GetOwner();
	}

	virtual FString GetOwnerName() const override
	{
		return GetNameSafe(Helper.GetEntityManager().GetOwner());
	}

	virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override
	{
		return StreamingState;
	}
	//~ End IPrimitiveComponent interface

	//~ Begin FDecalPrimitiveOwnerComponent interface
	virtual FDecalPrimitive const* GetDecalPrimitive() const override
	{
		return Helper.Primitive;
	}
	//~ End FDecalPrimitiveOwnerComponent interface

private:
	FMassDecalRenderStateHelper& Helper;
	/** Never attached, the decal primitive is not handed to the render asset streamer. */
	mutable FRenderAssetOwnerStreamingState StreamingState;
};
#endif // WITH_EDITOR

FMassDecalRenderStateHelper::FMassDecalRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager)
	: Super(InEntityHandle, InEntityManager)
{
}

FMassDecalRenderStateHelper::~FMassDecalRenderStateHelper() = default;

bool FMassDecalRenderStateHelper::RefreshShouldCreateRenderState(const FMassDecalFragment& DecalFragment)
{
	// A decal drawn in neither context has nothing to contribute, and a degenerate projection box cannot cover any pixels.
	// FApp::CanEverRender rules out servers and commandlets up front.
	// The decal proxy only consults the editor flag under WITH_EDITOR.
	bool bDrawsInAnyView = DecalFragment.bDrawInGame;
#if WITH_EDITOR
	bDrawsInAnyView |= DecalFragment.bDrawInEditor;
#endif
	bShouldCreateRenderState = bDrawsInAnyView
		&& DecalFragment.DecalSize.GetAbsMin() > UE_KINDA_SMALL_NUMBER
		&& FApp::CanEverRender();
	return bShouldCreateRenderState;
}

#if WITH_EDITOR
void FMassDecalRenderStateHelper::OnRenderingAvailable()
{
	// The gate cached FApp::CanEverRender() from before rendering came up.
	if (const FMassDecalFragment* DecalFragment = GetEntityManager().GetConstSharedFragmentDataPtr<FMassDecalFragment>(EntityHandle))
	{
		RefreshShouldCreateRenderState(*DecalFragment);
	}
	Super::OnRenderingAvailable();
}
#endif // WITH_EDITOR

TOptional<FMassDecalRenderStateHelper::FAuthoredFragments> FMassDecalRenderStateHelper::TryReadAuthoredFragments() const
{
	FMassEntityManager& Manager = GetEntityManager();
	const FMassDecalFragment* DecalFragment = Manager.GetConstSharedFragmentDataPtr<FMassDecalFragment>(EntityHandle);
	const FMassDecalInstanceFragment* InstanceFragment = Manager.GetFragmentDataPtr<FMassDecalInstanceFragment>(EntityHandle);
	if (!DecalFragment || !InstanceFragment)
	{
		return {};
	}
	return FAuthoredFragments
	{
		.Decal = *DecalFragment,
		.Instance = *InstanceFragment,
		.Transform = UE::MassEngine::RenderPose::GetRenderTransform(FMassEntityView(Manager, EntityHandle)),
	};
}

void FMassDecalRenderStateHelper::InitializeDesc(const FAuthoredFragments& Authored, const bool bShouldFade)
{
	Desc.DecalMaterial = UE::MassEngine::Decal::ResolveDecalMaterial(Authored.Decal);

	// Null on purpose: there is no UDecalComponent. The decal proxy does not read it, FDecalPrimitive::CreateSingle breaks sort ties with the primitive scene id.
	// So same-material decals with equal SortOrder keep their draw order while their primitives live, and it can change when one is rebuilt.
	// Overlapping decals that must keep their order need distinct SortOrder values.
	Desc.Component = nullptr;

	Desc.InitializationWorldTimeSeconds = Authored.Instance.SpawnTimeSeconds;
	Desc.FadeDuration = Authored.Decal.FadeDuration;
	Desc.FadeStartDelay = Authored.Decal.FadeStartDelay;
	Desc.FadeInDuration = Authored.Decal.FadeInDuration;
	Desc.FadeInStartDelay = Authored.Decal.FadeInStartDelay;

	// Load-bearing: both default to false on the desc, and the decal proxy hides the decal in every view whose flag is unset.
	Desc.bDrawInGame = Authored.Decal.bDrawInGame;
	Desc.bDrawInEditor = Authored.Decal.bDrawInEditor;

	Desc.bShouldFade = bShouldFade;

	// Taken at creation, a change rebuilds (NeedsRebuild).
	Desc.SortOrder = Authored.Decal.SortOrder;

	RefreshDescTransform(Authored);
	RefreshDescVisualProperties(Authored);
}

void FMassDecalRenderStateHelper::RefreshDescTransform(const FAuthoredFragments& Authored)
{
	Desc.TransformWithDecalScale = UE::MassEngine::Decal::MakeTransformIncludingDecalSize(Authored.Transform, Authored.Decal.DecalSize);
	Desc.Bounds = UE::MassEngine::Decal::CalcDecalBounds(Authored.Transform, Authored.Decal.DecalSize);
}

void FMassDecalRenderStateHelper::RefreshDescVisualProperties(const FAuthoredFragments& Authored)
{
	Desc.FadeScreenSize = Authored.Decal.FadeScreenSize;
	Desc.DecalColor = Authored.Instance.DecalColor;
}

void FMassDecalRenderStateHelper::CreateDecalRenderState(const FAuthoredFragments& Authored, FMassDecalUpdateContext* Context)
{
	checkf(!Primitive, TEXT("Expecting no decal primitive when creating a decal's render state"));

	// A null scene (server, -nullrhi, a purged editor scene) gets no primitive.
	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	if (!Scene || !Scene->GetRenderScene())
	{
		return;
	}

	// Decals do not fade while editing, only in PIE and game.
	// Matches the UDecalComponent constructor of FDecalDesc.
	const UWorld* World = GetWorld();
	const bool bShouldFade = !GIsEditor || (World && World->IsPlayInEditor());

	InitializeDesc(Authored, bShouldFade);

	FDecalPrimitive::FOwnerInfo OwnerInfo;
	OwnerInfo.Owner = GetEntityManager().GetOwner();
#if WITH_EDITOR
	if (!PrimitiveComponent)
	{
		PrimitiveComponent = MakeUnique<FPrimitiveComponent>(*this);
	}
	OwnerInfo.PrimitiveComponentInterface = PrimitiveComponent.Get();
#endif // WITH_EDITOR
	Primitive = FDecalPrimitive::CreateSingle(*Scene, Desc, Desc.InitializationWorldTimeSeconds, OwnerInfo);
}

bool FMassDecalRenderStateHelper::NeedsRebuild(const FAuthoredFragments& Authored) const
{
	// The draw flags, the sort order and the material are read only when the primitive is built.
	if (Desc.bDrawInGame != Authored.Decal.bDrawInGame || Desc.SortOrder != Authored.Decal.SortOrder)
	{
		return true;
	}
#if WITH_EDITOR
	// Without WITH_EDITOR, the decal proxy never reads it.
	if (Desc.bDrawInEditor != Authored.Decal.bDrawInEditor)
	{
		return true;
	}
#endif
	// The fade is armed when the primitive is built. Rebuilding is a choice, UpdateInstances could replace the lifetime fade in place.
	// A proxy built without bShouldFade, or whose fades all stay off, cannot observe them: only a positive duration arms a fade.
	const bool bAnyFade = Desc.FadeDuration > 0.f || Desc.FadeInDuration > 0.f
		|| Authored.Decal.FadeDuration > 0.f || Authored.Decal.FadeInDuration > 0.f;
	if (Desc.bShouldFade && bAnyFade
		&& (Desc.FadeDuration != Authored.Decal.FadeDuration
			|| Desc.FadeStartDelay != Authored.Decal.FadeStartDelay
			|| Desc.FadeInDuration != Authored.Decal.FadeInDuration
			|| Desc.FadeInStartDelay != Authored.Decal.FadeInStartDelay
			|| Desc.InitializationWorldTimeSeconds != Authored.Instance.SpawnTimeSeconds))
	{
		return true;
	}
	return Desc.DecalMaterial != UE::MassEngine::Decal::ResolveDecalMaterial(Authored.Decal);
}

void FMassDecalRenderStateHelper::UpdateDecalRenderState(const FAuthoredFragments& Authored, const EMassRenderStateChange Changes, FMassDecalUpdateContext* Context)
{
	check(Primitive);

	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	checkf(Scene, TEXT("A decal with a live proxy must still have its scene"));

	// Only what the update hands the proxy, so NeedsRebuild keeps comparing against what the proxy was built with.
	// The fade fields and the spawn time are left alone: a change to them goes through NeedsRebuild, never in place.
	RefreshDescTransform(Authored);
	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty))
	{
		RefreshDescVisualProperties(Authored);
	}

	FMassDecalUpdate Update;
	Update.Primitive = Primitive;
	Update.TransformWithDecalScale = Desc.TransformWithDecalScale;
	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty))
	{
		Update.Values = UE::MassEngine::Decal::Private::MakeDecalValues(Desc);
	}
	FMassDecalUpdateContext::UpdateDecal(Context, Update, Scene);
}

EMassRenderStateCreateResult FMassDecalRenderStateHelper::CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context)
{
	// Defensive: the only context without a decal context is a world without a scene, and the create pass does not run for one.
	FMassDecalUpdateContext* DecalContext = Context.GetDecalContext();
	if (!DecalContext)
	{
		return EMassRenderStateCreateResult::Done;
	}

	if (const TOptional<FAuthoredFragments> Authored = TryReadAuthoredFragments())
	{
		CreateDecalRenderState(*Authored, DecalContext);
	}
	return EMassRenderStateCreateResult::Done;
}

EMassRenderStateApplyResult FMassDecalRenderStateHelper::ApplyChangesInPlace(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context)
{
	// A move cannot open the gate, so without a proxy only the decal signals have anything to do.
	if (!Primitive && !EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty | EMassRenderStateChange::DecalRenderStateInvalidated))
	{
		return EMassRenderStateApplyResult::Applied;
	}

	const TOptional<FAuthoredFragments> Authored = TryReadAuthoredFragments();
	if (!Authored)
	{
		return EMassRenderStateApplyResult::Applied;
	}

	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalRenderStateInvalidated))
	{
		RefreshShouldCreateRenderState(Authored->Decal);
		return EMassRenderStateApplyResult::RebuildProxy;
	}

	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty))
	{
		// The in-place signal can still flip the gate through a size change, or touch a field the live proxy cannot take in place.
		const bool bHadGate = bShouldCreateRenderState;
		if (RefreshShouldCreateRenderState(Authored->Decal) != bHadGate || (Primitive && NeedsRebuild(*Authored)))
		{
			return EMassRenderStateApplyResult::RebuildProxy;
		}
	}

	// The cull mode of the cached draw comes from the primitive transform, so a move that mirrors the decal rebuilds, as UDecalComponent does.
	if (Primitive && (UE::MassEngine::Decal::MakeTransformIncludingDecalSize(Authored->Transform, Authored->Decal.DecalSize).GetDeterminant() < 0.0)
		!= (Desc.TransformWithDecalScale.GetDeterminant() < 0.0))
	{
		return EMassRenderStateApplyResult::RebuildProxy;
	}

	if (Primitive)
	{
		UpdateDecalRenderState(*Authored, Changes, Context.GetDecalContext());
	}
	return EMassRenderStateApplyResult::Applied;
}

void FMassDecalRenderStateHelper::ReleaseRenderState(FMassDestroyRenderStateContext* Context)
{
	if (!Primitive)
	{
		return;
	}

	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	checkf(Scene, TEXT("A decal cannot hold a proxy in a world without a scene"));
	FMassDestroyRenderStateContext::DestroyProxy(Context, Primitive, Scene);

	// The removal deletes the primitive on the render thread.
	Primitive = nullptr;
#if WITH_EDITOR
	if (PrimitiveComponent)
	{
		PrimitiveComponent->NotifyRenderStateChanged();
	}
#endif // WITH_EDITOR
}

TNotNull<const UScriptStruct*> FMassDecalRenderStateHelper::GetSceneProxyCreatedTagType() const
{
	return FMassDecalSceneProxyCreatedTag::StaticStruct();
}
