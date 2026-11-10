// Copyright Epic Games, Inc. All Rights Reserved.

#include "Decal/MassDecalRenderStateHelper.h"

#include "Decal/MassDecalUpdateContext.h"
#include "Decal/MassEngineDecalFragments.h"
#include "Decal/MassEngineDecalUtils.h"
#include "DeferredDecalSceneProxyDesc.h"
#include "Engine/World.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "MassCreateRenderStateContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassUpdateRenderStateContext.h"
#include "Misc/App.h"
#include "SceneInterface.h"
#include "SceneProxies/DeferredDecalProxy.h"


namespace UE::MassEngine::Decal::Private
{
	/**
	 * The batch entry for a proxy, built from the desc the proxy was given.
	 * FScene::BatchUpdateDecals re-applies the transform and re-arms the fade on every entry, so an entry must repeat what the proxy holds.
	 */
	static FDeferredDecalUpdateParams MakeUpdateParams(const FDeferredDecalSceneProxyDesc& Desc, FDeferredDecalProxy* DecalProxy
		, const FDeferredDecalUpdateParams::EOperationType OperationType)
	{
		FDeferredDecalUpdateParams Params;
		Params.Transform = Desc.TransformWithDecalScale;
		Params.DecalProxy = DecalProxy;
		Params.Bounds = Desc.Bounds;
		Params.AbsSpawnTime = Desc.InitializationWorldTimeSeconds;
		// The batch re-arms the fade from any non-zero FadeDuration, so a proxy built without bShouldFade sends zero.
		// A zero FadeDuration makes the batch clear the fade-out and skip InitializeFadingParameters, which leaves the fade-in unarmed too.
		Params.FadeDuration = Desc.bShouldFade ? Desc.FadeDuration : 0.f;
		Params.FadeStartDelay = Desc.FadeStartDelay;
		Params.FadeInDuration = Desc.FadeInDuration;
		Params.FadeInStartDelay = Desc.FadeInStartDelay;
		Params.FadeScreenSize = Desc.FadeScreenSize;
		// The params default this to 0 and the desc to INDEX_NONE, so it is always copied.
		Params.SortOrder = Desc.SortOrder;
		Params.DecalColor = Desc.DecalColor;
		Params.OperationType = OperationType;
		return Params;
	}
}

FMassDecalRenderStateHelper::FMassDecalRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager)
	: Super(InEntityHandle, InEntityManager)
{
}

bool FMassDecalRenderStateHelper::RefreshShouldCreateRenderState(const FMassDecalFragment& DecalFragment)
{
	// A decal drawn in neither context has nothing to contribute, and a degenerate projection box cannot cover any pixels.
	// FApp::CanEverRender rules out servers and commandlets up front.
	// FDeferredDecalProxy::IsShown only consults the editor flag under WITH_EDITOR.
	bool bDrawsInAnyView = DecalFragment.bDrawInGame;
#if WITH_EDITOR
	bDrawsInAnyView |= DecalFragment.bDrawInEditor;
#endif
	bShouldCreateRenderState = bDrawsInAnyView
		&& DecalFragment.DecalSize.GetAbsMin() > UE_KINDA_SMALL_NUMBER
		&& FApp::CanEverRender();
	return bShouldCreateRenderState;
}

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
		.Transform = Manager.GetFragmentDataChecked<FTransformFragment>(EntityHandle).GetTransform(),
	};
}

void FMassDecalRenderStateHelper::InitializeDesc(const FAuthoredFragments& Authored, const bool bShouldFade)
{
	Desc.DecalMaterial = UE::MassEngine::Decal::ResolveDecalMaterial(Authored.Decal);

	// Null on purpose: there is no component, and the renderer only reads this as an opaque sort tiebreak, never dereferencing it.
	// Every Mass decal ties at zero, so same-material decals with equal SortOrder have no stable draw order from frame to frame or view to view.
	// Overlapping decals that must keep their order need distinct SortOrder values.
	Desc.Component = nullptr;

	Desc.InitializationWorldTimeSeconds = Authored.Instance.SpawnTimeSeconds;
	Desc.FadeDuration = Authored.Decal.FadeDuration;
	Desc.FadeStartDelay = Authored.Decal.FadeStartDelay;
	Desc.FadeInDuration = Authored.Decal.FadeInDuration;
	Desc.FadeInStartDelay = Authored.Decal.FadeInStartDelay;

	// Load-bearing: both default to false on the desc, and FDeferredDecalProxy::IsShown hides the decal in every view whose flag is unset.
	Desc.bDrawInGame = Authored.Decal.bDrawInGame;
	Desc.bDrawInEditor = Authored.Decal.bDrawInEditor;

	Desc.bShouldFade = bShouldFade;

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
	Desc.SortOrder = Authored.Decal.SortOrder;
	Desc.DecalColor = Authored.Instance.DecalColor;
}

void FMassDecalRenderStateHelper::CreateDecalRenderState(const FAuthoredFragments& Authored, FMassDecalUpdateContext* Context)
{
	checkf(!SceneProxy, TEXT("Expecting no scene proxy when creating a decal's render state"));

	// A null scene (server, -nullrhi, a purged editor scene) drops the batch, so neither the add nor the removal would reach the proxy.
	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	if (!Scene || !Scene->GetRenderScene())
	{
		return;
	}

	// Decals do not fade while editing, only in PIE and game.
	// Matches the UDecalComponent constructor of FDeferredDecalSceneProxyDesc.
	const UWorld* World = GetWorld();
	const bool bShouldFade = !GIsEditor || (World && World->IsPlayInEditor());

	InitializeDesc(Authored, bShouldFade);
	SceneProxy = new FDeferredDecalProxy(Desc);
	FMassDecalUpdateContext::UpdateDecal(Context
		, UE::MassEngine::Decal::Private::MakeUpdateParams(Desc, SceneProxy, FDeferredDecalUpdateParams::EOperationType::AddToSceneAndUpdate), Scene);
}

bool FMassDecalRenderStateHelper::NeedsRebuild(const FAuthoredFragments& Authored) const
{
	// The draw flags and the material are read only by the proxy constructor.
	if (Desc.bDrawInGame != Authored.Decal.bDrawInGame)
	{
		return true;
	}
#if WITH_EDITOR
	// Without WITH_EDITOR, FDeferredDecalProxy::IsShown never reads it.
	if (Desc.bDrawInEditor != Authored.Decal.bDrawInEditor)
	{
		return true;
	}
#endif
	// The fade fields and the spawn time reach the batch, but it skips them when FadeDuration is zero and never clears a disabled fade-in.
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
	check(SceneProxy);

	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	checkf(Scene, TEXT("A decal with a live proxy must still have its scene"));

	// Only what the update hands the proxy, so NeedsRebuild keeps comparing against what the proxy was built with.
	// The fade fields and the spawn time are left alone: a change to them goes through NeedsRebuild, never in place.
	RefreshDescTransform(Authored);
	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty))
	{
		RefreshDescVisualProperties(Authored);
	}

	FMassDecalUpdateContext::UpdateDecal(Context
		, UE::MassEngine::Decal::Private::MakeUpdateParams(Desc, SceneProxy, FDeferredDecalUpdateParams::EOperationType::Update), Scene);
}

EMassRenderStateCreateResult FMassDecalRenderStateHelper::TryCreateRenderState(FMassCreateRenderStateContext& Context)
{
	if (SceneProxy || !bShouldCreateRenderState)
	{
		return EMassRenderStateCreateResult::Done;
	}

	// Defensive: the only context without a decal batch is a world without a scene, and the create pass does not run for one.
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

EMassRenderStateApplyResult FMassDecalRenderStateHelper::ApplyChanges(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context)
{
	// A move cannot open the gate, so without a proxy only the decal signals have anything to do.
	if (!SceneProxy && !EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty | EMassRenderStateChange::DecalRenderStateInvalidated))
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
		// With neither a proxy to drop nor one to create, the refreshed gate is all the change amounts to.
		const bool bCreates = RefreshShouldCreateRenderState(Authored->Decal);
		return (SceneProxy || bCreates) ? EMassRenderStateApplyResult::RebuildProxy : EMassRenderStateApplyResult::Applied;
	}

	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::DecalVisualProperty))
	{
		// The in-place signal can still flip the gate through a size change, or touch a field the live proxy cannot take in place.
		const bool bHadGate = bShouldCreateRenderState;
		if (RefreshShouldCreateRenderState(Authored->Decal) != bHadGate || (SceneProxy && NeedsRebuild(*Authored)))
		{
			return EMassRenderStateApplyResult::RebuildProxy;
		}
	}

	if (SceneProxy)
	{
		UpdateDecalRenderState(*Authored, Changes, Context.GetDecalContext());
	}
	return EMassRenderStateApplyResult::Applied;
}

void FMassDecalRenderStateHelper::DestroyRenderState(FMassDestroyRenderStateContext* Context)
{
	if (!SceneProxy)
	{
		return;
	}

	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	checkf(Scene, TEXT("A decal cannot hold a proxy in a world without a scene"));
	FMassDestroyRenderStateContext::DestroyProxy(Context, SceneProxy, Scene);

	// Ownership passed to the scene: the RemoveFromSceneAndDelete operation deletes the proxy on the render thread.
	SceneProxy = nullptr;
}

void FMassDecalRenderStateHelper::InvalidateRenderState(FMassDestroyRenderStateContext* Context)
{
	DestroyRenderState(Context);
	// Cleared even without a proxy: a decal that could not be added when it was last tagged gets another look at the next create pass.
	RemoveSceneProxyCreatedTag();
}

TNotNull<const UScriptStruct*> FMassDecalRenderStateHelper::GetSceneProxyCreatedTagType() const
{
	return FMassDecalSceneProxyCreatedTag::StaticStruct();
}
