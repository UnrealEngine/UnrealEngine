// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Light/MassLightRenderStateHelper.h"

#include "Engine/Scene.h"
#include "Light/MassEngineLightFragments.h"
#include "Light/MassEngineLightUtils.h"
#include "Light/MassLocalLightProxyBuilder.h"
#include "LightSceneDesc.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassCreateRenderStateContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "MassUpdateRenderStateContext.h"
#include "Misc/App.h"
#include "StateStream/StateStreamLightUtils.h"
#include "StateStreamTypeId.h"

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
	return UE::MassEngine::RenderPose::GetRenderTransform(FMassEntityView(GetEntityManager(), EntityHandle));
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

EMassRenderStateCreateResult FMassLightRenderStateHelper::CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context)
{
	// Without a scene the pass still runs, so the light leaves the query tagged and is not re-examined every frame.
	FSceneInterface* Scene = Context.GetScene();
	if (!Scene)
	{
		return EMassRenderStateCreateResult::Done;
	}

	// FLightSceneProxy's constructor asserts on both of these, and neither can come from the fragments.
	FLocalLightSceneProxyDesc& Desc = Builder->GetLocalLightSceneProxyDesc();
	Desc.SceneInterface = Scene;
	Desc.LightComponentId = LightComponentId;

	// Creates the entity and gives it the proxy and its transform; builds no proxy when no renderer would consume the entity (a null scene,
	// no state stream).
	const FTransform Transform = GetTransform();
	SceneProxy = UE::StateStream::Light::CreateSceneProxy(Scene->GetWorld(), UE::StateStream::Light::TLightSceneDesc<UE::StateStream::Light::FEntity>
	{
		.EntityHandle = &StateStreamHandle,
		.ComponentId = LightComponentId,
		.LightTransform = UE::StateStream::Light::MakeTransformComponent(Transform, FVector4(Transform.GetLocation(), 1.0)),
		.SourceTypeId = UE::StateStream::GetSourceTypeId<FMassLightRenderStateHelper>(),
		.ComponentMobility = Desc.bMovable ? EComponentMobility::Movable : EComponentMobility::Static
	}, [this](const UE::StateStream::Light::TLightSceneDesc<UE::StateStream::Light::FEntity>&) { return Builder->CreateSceneProxy(); });
	return EMassRenderStateCreateResult::Done;
}

EMassRenderStateApplyResult FMassLightRenderStateHelper::ApplyChangesInPlace(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context)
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
			StateStreamHandle.SetComponentData(UE::StateStream::Light::FColorComponent
			{
				.Color = ColorUpdate.ColoredBrightness,
				.IndirectLightingScale = ColorUpdate.IndirectLightingScale,
				.VolumetricScatteringIntensity = ColorUpdate.VolumetricScatteringIntensity
			});
		}
		else
		{
			RefreshDesc(Authored);
			return EMassRenderStateApplyResult::RebuildProxy;
		}
	}

	// The desc holds no transform, so a move touches nothing but the live proxy.
	if (SceneProxy && EnumHasAnyFlags(Changes, EMassRenderStateChange::Transform))
	{
		// Without scale: the light math treats LightToWorld as rigid and the radius carries the size.
		const FTransform Transform = GetTransform();
		StateStreamHandle.SetComponentData(UE::StateStream::Light::MakeTransformComponent(Transform, FVector4(Transform.GetLocation(), 1.0)));
	}

	return EMassRenderStateApplyResult::Applied;
}

void FMassLightRenderStateHelper::ReleaseRenderState(FMassDestroyRenderStateContext* Context)
{
	if (!SceneProxy)
	{
		return;
	}

	// No scene call: the renderer removes the light and deletes the proxy when it consumes the deletion.
	UE::StateStream::Light::ReleaseSceneProxy(UE::StateStream::Light::MakeProxyRelease(StateStreamHandle, SceneProxy));
}

TNotNull<const UScriptStruct*> FMassLightRenderStateHelper::GetSceneProxyCreatedTagType() const
{
	return FMassLightSceneProxyCreatedTag::StaticStruct();
}

#if WITH_EDITOR
void FMassLightRenderStateHelper::OnRenderingAvailable()
{
	// The desc's bShouldCreateRenderState cached FApp::CanEverRender() from before rendering came up.
	if (GetEntityManager().GetFragmentDataPtr<FMassLightFragment>(EntityHandle))
	{
		RefreshDesc(ReadAuthoredFragments());
	}
	Super::OnRenderingAvailable();
}
#endif // WITH_EDITOR
