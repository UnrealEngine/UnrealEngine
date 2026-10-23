// Copyright Epic Games, Inc. All Rights Reserved.

#include "Light/MassLightRenderStateHelper.h"

#include "Engine/Scene.h"
#include "Light/MassAddLightContext.h"
#include "Light/MassEngineLightFragments.h"
#include "Light/MassEngineLightUtils.h"
#include "Light/MassLocalLightProxyBuilder.h"
#include "LightSceneDesc.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "MassCreateRenderStateContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineTypes.h"
#include "MassUpdateRenderStateContext.h"
#include "Misc/App.h"

//----------------------------------------------------------------------//
// FMassLightRenderStateHelper
//----------------------------------------------------------------------//
FMassLightRenderStateHelper::FMassLightRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager
	, TUniquePtr<FMassLocalLightProxyBuilder>&& InBuilder)
	: Super(InEntityHandle, InEntityManager)
	, Builder(MoveTemp(InBuilder))
	, LightComponentId(FLightComponentId::GetNextId())
{
	checkf(Builder, TEXT("A light helper is only built for a light type with a builder; the setup pass tags the others unsupported"));
}

FMassLightRenderStateHelper::~FMassLightRenderStateHelper() = default;

bool FMassLightRenderStateHelper::RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment)
{
	if (!Builder)
	{
		bShouldCreateRenderState = false;
		return false;
	}

	// FApp::CanEverRender covers servers and commandlets, whose FNullScene would accept the proxy and drop it on the floor.
	const bool bFragmentsRender = Builder->RefreshFromFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment);
	bShouldCreateRenderState = bFragmentsRender && FApp::CanEverRender();
	return bShouldCreateRenderState;
}

bool FMassLightRenderStateHelper::RefreshDesc(const FAuthoredFragments& Authored)
{
	return RefreshDesc(Authored.Light, Authored.Radiance, Authored.Influence, Authored.Assets);
}

FMassLightRenderStateHelper::FAuthoredFragments FMassLightRenderStateHelper::ReadAuthoredFragments() const
{
	FMassEntityManager& Manager = GetEntityManager();
	return FAuthoredFragments
	{
		.Light = Manager.GetFragmentDataChecked<FMassLightFragment>(EntityHandle),
		.Radiance = Manager.GetFragmentDataChecked<FMassLightRadianceFragment>(EntityHandle),
		.Influence = Manager.GetFragmentDataChecked<FMassLightInfluenceFragment>(EntityHandle),
		.Assets = Manager.GetConstSharedFragmentDataPtr<FMassLightAssetsFragment>(EntityHandle),
	};
}

FTransform FMassLightRenderStateHelper::GetTransform() const
{
	return GetEntityManager().GetFragmentDataChecked<FTransformFragment>(EntityHandle).GetTransform();
}

bool FMassLightRenderStateHelper::HasBuilderForLightType(const EMassLightType LightType) const
{
	if (!Builder)
	{
		return RejectedLightType == LightType;
	}
	ELightComponentType LightComponentType = LightType_Point;
	return UE::MassEngine::Light::TryGetLightComponentType(LightType, LightComponentType) && LightComponentType == Builder->GetLightType();
}

void FMassLightRenderStateHelper::ResetBuilderForLightType(const EMassLightType LightType)
{
	Builder = UE::MassEngine::Light::CreateLocalLightProxyBuilder(LightType);
	RejectedLightType.Reset();
	if (!Builder)
	{
		// Survives Test and Shipping, unlike an assert.
		// The entity keeps its render state and creates nothing until the type is supported again.
		UE_LOGF(LogMassEngine, Error, "Unhandled EMassLightType %d on entity %d; the entity stops being a light until its light type is one MassEngine presents"
			, static_cast<int32>(LightType), EntityHandle.Index);
		RejectedLightType = LightType;
		bShouldCreateRenderState = false;
	}
}

EMassRenderStateCreateResult FMassLightRenderStateHelper::TryCreateRenderState(FMassCreateRenderStateContext& Context)
{
	if (SceneProxy || !bShouldCreateRenderState || !Builder)
	{
		return EMassRenderStateCreateResult::Done;
	}

	// Without a scene the pass still runs, so the light leaves the query tagged and is not re-examined every frame.
	FMassAddLightContext* LightContext = Context.GetLightContext();
	if (!LightContext)
	{
		return EMassRenderStateCreateResult::Done;
	}

	// FLightSceneProxy's constructor asserts on both of these, and neither can come from the fragments.
	FLocalLightSceneProxyDesc& Desc = Builder->GetLocalLightSceneProxyDesc();
	Desc.SceneInterface = LightContext->GetScene();
	Desc.LightComponentId = LightComponentId;

	SceneProxy = Builder->CreateSceneProxy();
	if (SceneProxy)
	{
		// The scene stamps this transform onto the proxy inside BatchAddLights, and removal later keys on the proxy alone.
		LightContext->Add(FLightSceneDesc{ .Transform = GetTransform(), .SceneProxy = SceneProxy });
	}
	return EMassRenderStateCreateResult::Done;
}

EMassRenderStateApplyResult FMassLightRenderStateHelper::ApplyChanges(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context)
{
	const bool bInvalidated = EnumHasAnyFlags(Changes, EMassRenderStateChange::LightRenderStateInvalidated);
	const bool bRadianceChanged = EnumHasAnyFlags(Changes, EMassRenderStateChange::LightDynamicProperty);

	if (bInvalidated || bRadianceChanged)
	{
		// A component-only removal strips the authored fragments at once and this render state through a deferred command,
		// so a signal raised before the removal can land in between.
		if (!GetEntityManager().GetFragmentDataPtr<FMassLightFragment>(EntityHandle))
		{
			return EMassRenderStateApplyResult::Applied;
		}
		const FAuthoredFragments Authored = ReadAuthoredFragments();

		// The builder is fixed per light type.
		// A pure transform change never reads the cold fragment: the two refreshing branches check it first.
		if (!HasBuilderForLightType(Authored.Light.LightType))
		{
			ResetBuilderForLightType(Authored.Light.LightType);
			RefreshDesc(Authored);
			return EMassRenderStateApplyResult::RebuildProxy;
		}

		// The type is still the rejected one: no desc to refresh and no proxy to rebuild until it changes.
		if (!Builder)
		{
			return EMassRenderStateApplyResult::Applied;
		}

		if (bInvalidated)
		{
			RefreshDesc(Authored);
			return EMassRenderStateApplyResult::RebuildProxy;
		}

		// A radiance change updates the live proxy in place when the builder can,
		// so a flickering light keeps its shadow history like a ULightComponent does.
		// Otherwise it rebuilds like an invalidation.
		FLightSceneColorDesc ColorUpdate;
		if (Builder->TryBuildRadianceUpdate(SceneProxy, bShouldCreateRenderState, Authored.Light, Authored.Radiance, Authored.Influence, Authored.Assets, ColorUpdate))
		{
			Context.AddLightColorUpdate(MoveTemp(ColorUpdate));
		}
		else
		{
			// With neither a proxy to drop nor one to create, the refreshed desc is all the change amounts to.
			const bool bCreates = RefreshDesc(Authored);
			if (SceneProxy || bCreates)
			{
				return EMassRenderStateApplyResult::RebuildProxy;
			}
		}
	}

	// The desc holds no transform, so a move touches nothing but the live proxy.
	if (SceneProxy && EnumHasAnyFlags(Changes, EMassRenderStateChange::Transform))
	{
		Context.AddLightTransformUpdate(FLightSceneDesc{ .Transform = GetTransform(), .SceneProxy = SceneProxy });
	}

	return EMassRenderStateApplyResult::Applied;
}

void FMassLightRenderStateHelper::DestroyRenderState(FMassDestroyRenderStateContext* Context)
{
	if (!SceneProxy)
	{
		return;
	}

	FSceneInterface* Scene = Context ? NotNullGet(Context->GetScene()) : GetScene();
	checkf(Scene, TEXT("A light cannot hold a proxy in a world without a scene"));
	FMassDestroyRenderStateContext::DestroyProxy(Context, SceneProxy, Scene);
	SceneProxy = nullptr;
}

TNotNull<const UScriptStruct*> FMassLightRenderStateHelper::GetSceneProxyCreatedTagType() const
{
	return FMassLightSceneProxyCreatedTag::StaticStruct();
}

void FMassLightRenderStateHelper::InvalidateRenderState(FMassDestroyRenderStateContext* Context)
{
	DestroyRenderState(Context);
	// Cleared even without a proxy: a light that could not be added when it was last tagged
	// gets another look at the next create pass.
	RemoveSceneProxyCreatedTag();
}
