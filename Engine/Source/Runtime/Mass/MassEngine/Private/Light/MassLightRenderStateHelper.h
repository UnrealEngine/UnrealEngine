// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityStateStream.h"
#include "LightComponentId.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/Optional.h"
#include "StateStream/LightStateStream.h"
#include "Templates/UniquePtr.h"

class FLightSceneProxy;
enum class EMassLightType : uint8;
struct FMassLightAssetsFragment;
struct FMassLightFragment;
struct FMassLightInfluenceFragment;
struct FMassLightRadianceFragment;
struct FMassLocalLightProxyBuilder;

/**
 * The render state of one light entity: the FMassRenderStateHelper operations over an FLightSceneProxy.
 *
 * Owns the live proxy, the create gate and the light component id, plus the FMassLocalLightProxyBuilder holding the desc for the light type the entity authors.
 * A light type change swaps the builder for one seeded for the new type, so the entity keeps its render state through it.
 * A type nothing can present leaves the helper without a builder: it creates nothing until the light fragment names a supported type again.
 *
 * A light proxy is not a primitive: it reaches the renderer through the light state stream and takes its transform and radiance in place,
 * which is why this kind does not sit under FMassPrimitiveRenderStateHelper.
 *
 * This helper owns the light's UE::StateStream::TStateStreamHandle<Light::FEntity> and writes it directly, like a ULightComponent:
 * creating the render state creates the entity with the proxy and its transform, a move writes Light::FTransformComponent, an in-place radiance change Light::FColorComponent,
 * and destroying releases the entity. FLightSceneExtension adds, updates, removes and deletes the light; no FSceneInterface light call is made here.
 * A state stream write enqueues no render command, so there is nothing for the passes to batch.
 */
struct FMassLightRenderStateHelper final : public FMassRenderStateHelper
{
public:
	using Super = FMassRenderStateHelper;

	/**
	 * InBuilder is the builder for the entity's light type, from UE::MassEngine::Light::CreateLocalLightProxyBuilder.
	 * The setup rejects an entity that gets none.
	 */
	FMassLightRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, TUniquePtr<FMassLocalLightProxyBuilder>&& InBuilder);
	/** Out of line: the builder is a forward declaration here, and TUniquePtr deletes it where the destructor is defined. */
	virtual ~FMassLightRenderStateHelper() override;

	/**
	 * Rewrites the desc from the fragments and recomputes the create gate,
	 * folding in whether this process renders at all (FApp::CanEverRender).
	 * Returns the new gate.
	 * The fragment form exists for the setup pass, which has the fragments at hand.
	 * Every later refresh reads them by entity handle.
	 */
	bool RefreshDesc(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment
		, const FMassLightAssetsFragment* AssetsFragment);

	FLightSceneProxy* GetSceneProxy() const
	{
		return SceneProxy;
	}

	//~ Begin FMassRenderStateHelper interface
	/**
	 * Whether the light gets render state: the authored fragments describe a light that renders, the process can render,
	 * and a builder exists for the light type.
	 */
	virtual bool ShouldCreateRenderState() const override
	{
		return bShouldCreateRenderState && Builder.IsValid();
	}

	virtual bool IsRenderStateCreated() const override
	{
		return SceneProxy != nullptr;
	}

	/** Not RenderStateDirty: that is the primitive sweep, and the light's own rebuild request is LightRenderStateInvalidated. */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::LightDynamicProperty | EMassRenderStateChange::LightRenderStateInvalidated;
	}

	virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override;
	//~ End FMassRenderStateHelper interface

private:
	//~ Begin FMassRenderStateHelper interface
	/**
	 * Creates the light's entity with a new proxy and its transform when a scene renders.
	 * Done either way, so the light leaves the create query.
	 */
	virtual EMassRenderStateCreateResult CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context) override;

	/**
	 * LightRenderStateInvalidated refreshes the desc and rebuilds.
	 * LightDynamicProperty updates the live proxy in place when the builder can
	 * (see FMassLocalLightProxyBuilder::TryBuildRadianceUpdate), and rebuilds otherwise.
	 * Transform updates the live proxy in place.
	 * The desc holds no transform.
	 */
	virtual EMassRenderStateApplyResult ApplyChangesInPlace(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override;

	/**
	 * Releases the light's entity: FLightSceneExtension removes the light and deletes the proxy when it consumes the deletion.
	 * The scene owns the proxy from the moment the entity carries it, so nothing is deleted here.
	 */
	virtual void ReleaseRenderState(FMassDestroyRenderStateContext* Context) override;

#if WITH_EDITOR
	virtual void OnRenderingAvailable() override;
#endif // WITH_EDITOR

	//~ End FMassRenderStateHelper interface

	/** The authored light fragments of the entity, read by handle. */
	struct FAuthoredFragments
	{
		const FMassLightFragment& Light;
		const FMassLightRadianceFragment& Radiance;
		const FMassLightInfluenceFragment& Influence;
		const FMassLightAssetsFragment* Assets;
	};

	FAuthoredFragments ReadAuthoredFragments() const;
	bool RefreshDesc(const FAuthoredFragments& Authored);

	/** The entity's render pose. */
	FTransform GetTransform() const;

	/**
	 * Whether the last reset settled on LightType: a builder seeded for it, or its rejection as a type nothing presents.
	 * Either way the caller has nothing to reset, so an unsupported type is logged once rather than on every signal.
	 */
	bool HasBuilderForLightType(EMassLightType LightType) const;

	/**
	 * Replaces the builder with one for LightType, or with none when nothing can present the type,
	 * in which case the create gate closes and the change is logged.
	 * The caller rebuilds the proxy afterwards.
	 */
	void ResetBuilderForLightType(EMassLightType LightType);

	TUniquePtr<FMassLocalLightProxyBuilder> Builder;

	/** The type the last reset rejected, set only while Builder is null. */
	TOptional<EMassLightType> RejectedLightType;

	/**
	 * The live proxy, null until the create pass builds it and again after a destroy.
	 * Owned by the scene once the entity carries it: the renderer deletes it when it consumes the entity's deletion.
	 */
	FLightSceneProxy* SceneProxy = nullptr;

	bool bShouldCreateRenderState = false;

	/**
	 * Assigned once at construction and kept for the entity's whole lifetime, across proxy recreates and builder swaps alike.
	 * FLightSceneProxy's constructor asserts it is valid.
	 */
	const FLightComponentId LightComponentId;

	/** The light's entity on the light state stream, valid while SceneProxy is set. */
	DECLARE_STATE_STREAM_HANDLE(UE::StateStream::Light::FEntity)
};
