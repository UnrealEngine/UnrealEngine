// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "HitProxies.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Misc/NotNull.h"
#include "SpriteSceneProxyDesc.h"
#include "StateStream/Annotation/AnnotationEntity.h"

class UMaterialInterface;
struct FMassEditorSpriteFragment;
struct FMassEditorSpriteVisualizationFragment;

/**
 * Presents one entity as an editor sprite: a billboard primitive whose only job is to carry the entity's hit proxy.
 *
 * For entities that render nothing of their own, so a viewport has no primitive of theirs to click.
 * The hit proxy comes from FMassTypeElementFragment through the inherited CreatePrimitiveHitProxies,
 * exactly as a Mass mesh's does.
 *
 * Owns its FMassRenderPrimitiveFragment rather than reading the entity's:
 * a light beside a mesh gets an icon too, and the mesh owns the entity's bounds fragment.
 * Reads its selection and hidden state from FMassEditorSpriteVisualizationFragment, not the mesh's fragment:
 * the editor selects and hides components individually, so the icon and the mesh beside it can disagree.
 * The desc lives here rather than in a fragment, unlike the static mesh desc that FMassRenderStaticMeshFragment carries:
 * nothing outside this helper reads it.
 *
 * Editor-only, and the desc is authored hidden in game the way UBillboardComponent is, so a world honouring the game
 * hidden flag creates no proxy at all.
 */
struct FMassSpriteRenderStateHelper final : public FMassPrimitiveRenderStateHelper
{
public:
	using Super = FMassPrimitiveRenderStateHelper;

	/**
	 * Derives the bounds and the desc from the fragments the setup pass has at hand.
	 * Every later refresh reads them from the entity.
	 */
	FMassSpriteRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassEditorSpriteFragment& SpriteFragment
		, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, const FTransform& Transform);
	virtual ~FMassSpriteRenderStateHelper() override = default;

	/** Source type of the helper's primitive state stream entity: this class. */
	virtual int32 GetEntitySourceTypeId() const override;

	/** Local and world bounds of the sprite the fragment describes, mirroring UBillboardComponent::CalcBounds. */
	static void CalculateSpriteBounds(const FMassEditorSpriteFragment& SpriteFragment, const FTransform& Transform, FBoxSphereBounds& OutLocalBounds
		, FBoxSphereBounds& OutWorldBounds);

	/**
	 * Writes the fields the sprite fragment and the sprite visualization fragment author, leaving the rest of the desc alone.
	 * A pure function of its inputs, so the desc can be built and asserted on without a world.
	 */
	static void InitializeSpriteSceneProxyDescFromFragments(const FMassEditorSpriteFragment& SpriteFragment
		, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, FSpriteSceneProxyDesc& OutSpriteSceneProxyDesc);

	//~ Begin FMassRenderStateHelper interface
	/**
	 * What the icon shows: where it sits, whether it renders selected, its own visualization rebuild request (hidden in editor),
	 * and the entity-wide primitive rebuild sweep.
	 */
	virtual EMassRenderStateChange GetHandledChanges() const override
	{
		return EMassRenderStateChange::Transform | EMassRenderStateChange::Selection | EMassRenderStateChange::EditorSpriteVisualization
			| EMassRenderStateChange::RenderStateDirty;
	}

	virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override;

	/** A live annotation counts as render state, as a live proxy does. */
	virtual bool IsRenderStateCreated() const override;
	//~ End FMassRenderStateHelper interface

	//~ Begin FMassPrimitiveRenderStateHelper interface
	virtual const FMassRenderPrimitiveFragment& GetRenderPrimitiveFragment() const override
	{
		return PrimitiveState;
	}
	virtual FMassRenderPrimitiveFragment& GetMutableRenderPrimitiveFragment() override
	{
		return PrimitiveState;
	}
	virtual FMassRenderPrimitiveFragment& GetMutableRenderPrimitiveFragment(const FMassEntityView& EntityView) override
	{
		return PrimitiveState;
	}
	/**
	 * Also requires a texture: an icon without one draws nothing, so the entity is tagged out of the create pass
	 * rather than retried every frame.
	 */
	virtual bool ShouldCreateRenderState() const override;

	/**
	 * The entity's render pose, so the icon sits where the entity is presented.
	 * Render-only by the mesh rule, UE::MassEngine::Mesh::HasRenderOnlyPose.
	 */
	virtual FMassPrimitiveRenderPose GetRenderPose(const FMassEntityView& EntityView) const override;

	virtual bool IsHiddenInEditor() const override;
	/** A sprite draws through FPrimitiveDrawInterface::DrawSprite, so it has no material slots at all. */
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const override;
	virtual int32 GetNumMaterials() const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
	//~ End FMassPrimitiveRenderStateHelper interface

protected:
	//~ Begin FMassPrimitiveRenderStateHelper interface
	/**
	 * Bounds refresh for a transform change and the rebuild sweep.
	 * The desc refreshes every time, since every change this kind hears about feeds it.
	 */
	virtual void RefreshFromFragments(EMassRenderStateChange Changes, const FMassEntityView& EntityView, const FTransform& RenderTransform
		, FMassRenderPrimitiveFragment& RenderPrimitiveFragment) override;

	/**
	 * The annotation in place of the proxy while annotations are enabled, retried rather than falling back to the proxy when its creation fails.
	 * The create rule has already answered a live annotation through IsRenderStateCreated.
	 */
	virtual EMassRenderStateCreateResult CreatePrimitiveRenderState(FMassCreateRenderStateContext& Context) override;

	/** Each of these two takes the annotation path while the icon renders as an annotation, and the proxy path otherwise. */
	virtual EMassRenderStateApplyResult ApplyChangesInPlace(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override;
	virtual void ReleaseRenderState(FMassDestroyRenderStateContext* Context) override;

	/**
	 * A live annotation is always invalidated, and without the primitive rebuild sweep:
	 * it has no PSO precache to re-arm, and the other primitive kinds on the entity are not its to rebuild.
	 */
	virtual bool PreInvalidateRenderState() override;
	virtual void PostInvalidateRenderState() override;
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() override;
	virtual const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const override;
	virtual void ResetSceneProxyDescUnsupportedProperties() override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy(EMassSceneProxyCreationError* OutError) override;
	//~ End FMassPrimitiveRenderStateHelper interface

private:
	/** Builds the bounds once and hands them to the base, which copies the custom primitive data, and to PrimitiveState. */
	FMassSpriteRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassEditorSpriteFragment& SpriteFragment
		, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, FMassRenderPrimitiveFragment&& InPrimitiveState);

	/** Writes the annotation components the fragments author, for the changes given. The owner component is written at creation. */
	void WriteAnnotationComponents(EMassRenderStateChange Changes);

	FSpriteSceneProxyDesc SpriteSceneProxyDesc;
	FMassRenderPrimitiveFragment PrimitiveState;

	/** Valid while the icon renders as an annotation instead of a proxy, decided at each render state creation. */
	DECLARE_STATE_STREAM_HANDLE(UE::StateStream::Annotation::FAnnotationEntity, AnnotationHandle)

private:

	/** The hit proxy the annotation draws with, released with the annotation entity rather than with stream history. */
	TRefCountPtr<HHitProxy> AnnotationHitProxy;

	/**
	 * Set by PreInvalidateRenderState when it invalidates an annotation, whose handle the release that follows resets.
	 * PostInvalidateRenderState reads it, only ever right after the PreInvalidateRenderState that wrote it.
	 */
	bool bInvalidatingAnnotation = false;
};

#endif // WITH_EDITOR
