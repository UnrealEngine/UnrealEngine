// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassRenderStateHelper.h"

#include "Components/ComponentInterfaces.h"
#include "Components/SceneComponent.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Engine/EngineTypes.h"
#include "HitProxies.h"
#include "PipelineStateCache.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "PSOPrecacheValidation.h"
#include "SceneTypes.h"
#include "Streaming/RenderAssetOwnerStreamingState.h"

struct FPrimitiveSceneProxyDesc;
struct FPrimitiveSceneDesc;
struct FMassRenderPrimitiveFragment;
class URuntimeVirtualTexture;
enum EShaderPlatform : uint16;

#define UE_API MASSENGINE_API

/**
 * Helper to handle all the communication to the renderer from Mass for all type of primitives.
 *
 * Implements the FMassRenderStateHelper contract over an FPrimitiveSceneProxy: the proxy creation state machine, PSO precaching,
 * the entity hit proxy and the in-place transform, selection and level-editing updates are shared by every primitive kind.
 * A kind supplies the desc, the proxy construction and RefreshFromFragments,
 * which re-derives the desc from the kind's authored fragments.
 */
struct FMassPrimitiveRenderStateHelper : FMassRenderStateHelper, IPrimitiveComponent
{
public:
	using Super = FMassRenderStateHelper;

	UE_API FMassPrimitiveRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment);
	UE_API virtual ~FMassPrimitiveRenderStateHelper() override;

	TConstArrayView<URuntimeVirtualTexture*> GetRuntimeVirtualTextures() const;
	bool IsFirstPersonRelevant() const;

	FPrimitiveComponentId GetPrimitiveSceneId() const override;
	virtual UObject const* AdditionalStatObject() const
	{
		return nullptr;
	}

	UE_API FMatrix GetRenderMatrix() const;

	// Used by FStaticMeshComponentHelper/FInstancedStaticMeshComponentHelper
	FTransform GetComponentTransform() const
	{
		return GetTransform();
	}

	/**
	 * The bounds, visibility and custom data the primitive publishes.
	 * Lives on the entity for the mesh kinds.
	 * A kind that must not share the entity's one FMassRenderPrimitiveFragment
	 * (the editor sprite beside a mesh) owns its copy and overrides both.
	 */
	UE_API virtual const FMassRenderPrimitiveFragment& GetRenderPrimitiveFragment() const;
	UE_API virtual FMassRenderPrimitiveFragment& GetMutableRenderPrimitiveFragment();

#if WITH_EDITOR
	UE_API virtual void NotifyRenderStateChanged();
	void UpdateSelection();
	void UpdateLevelInstanceEditingState();
	/**
	 * Whether the entity's publisher hid this primitive in the editor, read from the entity on every visibility update.
	 * The mesh kinds read FMassEditorVisualizationFragment.
	 * A kind with its own visualization fragment (the editor sprite) overrides this to read it.
	 */
	UE_API virtual bool IsHiddenInEditor() const;
#endif // WITH_EDITOR
	bool IsDrawnInGame() const;
	bool CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority NewPSOPrecachePriority = EPSOPrecachePriority::High);
	bool IsPSOPrecaching() const;
	/**
	 * Re-arms PSO precaching after a change that alters the collected PSOs
	 * (mesh, materials, or visual flags feeding the precache params).
	 * Clears the latch MarkPrecachePSOsRequired sets, so the next create pass collects and precaches again.
	 */
	UE_API virtual void InvalidatePSOPrecache();
	UE_API virtual void MarkPrecachePSOsRequired();
	void SetCollisionEnabled(bool bInCollisionEnabled);
	UE_API virtual void UpdateVisibility();
	void UpdateTransform();
	UE_API bool IsRenderStateDelayed() const;

	EComponentMobility::Type GetMobility() const;

	//~ Begin FMassRenderStateHelper interface
	/**
	 * The create pass over one primitive, and the owner of its create state:
	 * DestroyEntity unless HasSomethingToPresent, then waits out a delayed PSO precache,
	 * Done when the render state exists or ShouldCreateRenderState refuses it, and CreateRenderStateAfterGate otherwise.
	 * Pending while precaching, or when the creation produced no render state, so the pass retries.
	 * A kind customizes the creation through HasSomethingToPresent and CreateRenderStateAfterGate.
	 */
	UE_API virtual EMassRenderStateCreateResult TryCreateRenderState(FMassCreateRenderStateContext& Context) final override;
	/**
	 * RefreshFromFragments for the kind, then the in-place updates the live proxy takes:
	 * transform, and in the editor selection and level-editing state.
	 * Any other handled change moved fields the proxy copied at construction,
	 * so the PSO precache is re-armed and RebuildProxy returned.
	 */
	UE_API virtual EMassRenderStateApplyResult ApplyChanges(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) override;
	UE_API virtual void DestroyRenderState(FMassDestroyRenderStateContext* Context) override;
	/**
	 * Detaches from the render asset streamer.
	 * The streamer keeps the primitive across proxy rebuilds, as it keeps a component across render state recreation.
	 */
	UE_API virtual void OnReleased() override;
	/**
	 * Destroys the proxy within the calling frame and clears the created tag,
	 * then raises RenderStateDirty so the dirty pass re-arms the PSO precache.
	 * Also acts without a proxy on a primitive the create pass gated out, so the next create pass runs ShouldCreateRenderState again.
	 * Deferring the destruction is not safe:
	 * dirty can mean the proxy's cached material state (e.g. the raw MaterialUB captured in its Nanite shading pipelines)
	 * already references a uniform buffer released by a shader recompile,
	 * and any dispatch before a deferred rebuild binds freed memory.
	 */
	UE_API virtual void InvalidateRenderState(FMassDestroyRenderStateContext* Context) override;
	/**
	 * FMassSceneProxyCreatedTag, the primitive kinds' tag.
	 * A primitive kind that must be gated apart from the meshes overrides it.
	 */
	UE_API virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const override;
	//~ End FMassRenderStateHelper interface

	//~ Begin IPrimitiveComponent interface
	UE_API virtual bool IsRenderStateDirty() const override;
	UE_API virtual bool IsRenderStateCreated() const override;
	UE_API virtual bool ShouldCreateRenderState() const override;
	UE_API virtual bool IsRegistered() const override;
	UE_API virtual bool IsUnreachable() const override;
	UE_API virtual bool IsStaticMobility() const override;
	UE_API virtual bool IsMipStreamingForced() const override;
	UE_API virtual UWorld* GetWorld() const override;
	UE_API virtual FSceneInterface* GetScene() const override;
	UE_API virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	/** The IPrimitiveComponent form of InvalidateRenderState, with no removal batch. */
	UE_API virtual void MarkRenderStateDirty() override;
	/**
	 * The engine's entry, reached outside the destroy pass by sweeps such as UStaticMesh::PreEditChange.
	 * Invalidates the render state when a proxy exists,
	 * so the passes rebuild the proxy from the asset as it stands whether or not the sweep recreates it.
	 */
	UE_API virtual void DestroyRenderState() override;
	/**
	 * The creation, reached from the create pass and from engine sweeps
	 * such as FStaticMeshComponentRecreateRenderStateContext on a mesh reimport.
	 * The created tag is the create pass's to add, once it finds the proxy in place.
	 */
	UE_API virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	UE_API virtual FString GetName() const override;
	UE_API virtual FString GetFullName() const override;
	UE_API virtual FTransform GetTransform() const override;
	/**
	 * The world bounds last published to the scene, as the component path returns its cached bounds.
	 * The render asset streamer reads them from its async refresh task, so they must not resolve through the entity manager.
	 * Empty until the first proxy creation publishes them.
	 */
	UE_API virtual const FBoxSphereBounds& GetBounds() const override;
	UE_API virtual float GetLastRenderTimeOnScreen() const override;
	UE_API virtual void GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const override;
	UE_API virtual UObject* GetUObject() override;
	UE_API virtual const UObject* GetUObject() const override;
	UE_API virtual void PrecachePSOs() override;
	UE_API virtual UObject* GetOwner() const override;
	UE_API virtual FString GetOwnerName() const override;
	UE_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	UE_API virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	UE_API virtual ULevel* GetComponentLevel() const override;
	UE_API virtual IPrimitiveComponent* GetLODParentPrimitive() const override;
	UE_API virtual float GetMinDrawDistance() const override;
	UE_API virtual float GetStreamingScale() const override;
	UE_API virtual void OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex) override;
	UE_API virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override;
	UE_API virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
#if WITH_EDITOR
	UE_API virtual HHitProxy* CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) override;
#endif // WITH_EDITOR
	UE_API virtual HHitProxy* CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override;
	//~ End IPrimitiveComponent interface

	//~ Begin Materials
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const = 0;
	virtual int32 GetNumMaterials() const = 0;
	UE_API FPrimitiveMaterialPropertyDescriptor GetUsedMaterialPropertyDesc(EShaderPlatform InShaderPlatform) const;
	//~ End Materials

protected:
	/**
	 * Re-derives the desc, and the bounds where the kind computes them, from the entity's authored fragments for Changes.
	 * Called by ApplyChanges before anything is pushed to the proxy,
	 * so both the in-place updates and a rebuild read a current desc.
	 * Reads by entity handle: the derived fragments the kind's setup added
	 * are present by the time a signal reaches the entity.
	 */
	virtual void RefreshFromFragments(EMassRenderStateChange Changes) = 0;

	/**
	 * Whether the primitive has anything to draw: when it has not, the create pass destroys its entity instead of building render state.
	 * Checked first, ahead of the gate, and true unless a kind overrides it.
	 */
	UE_API virtual bool HasSomethingToPresent() const;

	/**
	 * The creation, once TryCreateRenderState found no render state, no precache to wait on, and a gate that passed.
	 * The gated-out and rebuild-pending states are already cleared.
	 * Precaches the PSOs and creates the proxy: Done once it exists, Pending otherwise, so the pass retries.
	 * A kind that prepares state the proxy build reads, or presents through something other than a proxy, overrides it.
	 */
	UE_API virtual EMassRenderStateCreateResult CreateRenderStateAfterGate(FMassCreateRenderStateContext& Context);

	UE_API virtual void InitializeSceneProxyDescDynamicProperties();
	UE_API virtual void ResetSceneProxyDescUnsupportedProperties();
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() = 0;
	virtual const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const = 0;
	virtual FPrimitiveSceneProxy* CreateSceneProxy(EMassSceneProxyCreationError* OutError) = 0;
	UE_API FPrimitiveSceneDesc BuildSceneDesc();

	/**
	 * The entity's current world bounds, read from its render primitive fragment.
	 * Game thread only.
	 */
	UE_API const FBoxSphereBounds& GetFragmentWorldBounds() const;

	/**
	 * The category the proxy reports to the mesh draw command stats.
	 * FMassPrimitiveRenderStateHelper unless a kind carries a category authored on the entity.
	 */
	UE_API virtual FName GetMeshDrawCommandStatsCategory() const;

	/**
	 * Lifetime of a primitive in the render asset streamer, and how it stays in sync with it.
	 *
	 *  Game thread (Mass processors, UEngine::Tick)        Render asset streamer
	 *  ============================================        ================================================
	 *  CREATE
	 *  TryCreateRenderState, proxy in the scene
	 *    NotifyStreamingPrimitiveUpdated ---------------->  NotifyPrimitiveUpdated_Concurrent: pending list
	 *      (kinds with HasStreamableRenderAssets only)
	 *
	 *  Streamer tick, inside UEngine::Tick, every frame
	 *    EnsureCompletion of the previous async task
	 *    IncrementalUpdate ------------------------------>  ParallelFor that blocks the game thread:
	 *                                                         GetStreamingRenderAssetInfo, which may read
	 *                                                         the entity manager, then pending -> attached
	 *    start the async task --------------------------->  RefreshFull on a worker reads only GetBounds
	 *                                                         (the published SceneDesc.Bounds), IsStaticMobility,
	 *                                                         GetStreamingScale and GetLastRenderTimeOnScreen
	 *
	 *  REBUILD (dirty pass RebuildProxy, InvalidateRenderState)
	 *    DestroyRenderState ----------------------------->  stays attached, as a component does
	 *    TryCreateRenderState, notify again ------------->  re-read from the pending list
	 *
	 *  RELEASE (destroy observer, frame N)
	 *    DestroyRenderState, ReleaseRenderStateHelper
	 *      OnReleased, NotifyPrimitiveDetached ---------->  references nulled, removal deferred:
	 *                                                         the running async task may still hold the pointer
	 *    FMassRenderStateHelperReleaseQueue: batch stamped N
	 *        |
	 *  Streamer tick of frame N+1 at the latest --------->  that async task is complete
	 *        |   (a release before tick N is synced at tick N, one after it at tick N+1)
	 *  FCoreDelegates::OnEndFrame of frame N+1: batch -> BeginCleanup
	 *        |
	 *  Render thread drained: helper deleted on the game thread
	 *
	 *  An exiting engine or a commandlet broadcasts no further OnEndFrame, so its batches go straight to BeginCleanup.
	 */

	/** Whether the kind reports render assets through GetStreamingRenderAssetInfo, which gates its registration with the streamer. */
	UE_API virtual bool HasStreamableRenderAssets() const;

	/**
	 * Hands the primitive to the render asset streamer, which attaches it as dynamic on its next update.
	 * Called once the proxy is in the scene, as the component path does on render state creation.
	 */
	void NotifyStreamingPrimitiveUpdated() const;

	/**
	 * Detaches the primitive from the render asset streamer, which holds a raw pointer to it.
	 * Game thread only.
	 */
	void DetachFromStreamingManager();

	enum class EProxyCreationState : uint8
	{
		None, // Constructed/Initialized
		Creating, // Actively creating the proxy
		Created, // Proxy is now created
		Delayed // Proxy creation delayed (used when PSO precaching is not ready when creating proxy)
	};

	EProxyCreationState ProxyState = EProxyCreationState::None;
	bool bRenderStateDirty = false;
	/**
	 * Set when the create pass tagged the entity without a proxy because ShouldCreateRenderState refused it, so an invalidation re-runs the gate.
	 * Cleared by DestroyRenderState, whose callers clear the tag or release the helper, and by a create pass that gets past the gate.
	 */
	bool bCreateGatedOut = false;

private:
	bool UsePSOPrecacheFallbackMaterial() const;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
public:
	UE_API virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted);

protected:
	void RequestRecreateRenderStateWhenPSOPrecacheFinished(const FGraphEventArray& PSOPrecacheCompileEvents);
	void SetupPrecachePSOParams(FPSOPrecacheParams& Params);
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) {}

	// Game-thread-only state: every writer (the create pass, the completion continuation, the invalidate)
	// runs on the game thread, which is what makes the plain int and the request array safe beside their atomic siblings.
	// Cached array of material PSO requests which can be used to boost the priority
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	// Atomic int used to track the last PSO precache events
	std::atomic<int> LatestPSOPrecacheJobSetCompleted = 0;
	int32 LatestPSOPrecacheJobSet = 0;
	// Helper flag to check if PSOs have been precached already
	std::atomic<bool> bPSOPrecacheCalled = false;
	std::atomic<bool> bPSOPrecacheRequired = false;
	// PSOs requested priority
	std::atomic<EPSOPrecachePriority> PSOPrecacheRequestPriority = EPSOPrecachePriority::Medium;
	static_assert((int)EPSOPrecachePriority::Highest < 1 << 2);
#endif

protected:
	// Copied data from fragment as scene proxy descriptors take a view on this array
	FCustomPrimitiveData CustomPrimitiveData;

	// Runtime data
	FPrimitiveSceneDesc SceneDesc;
	FPrimitiveSceneInfoData PrimitiveSceneData{};

	/** Attachment state with the render asset streamer. */
	mutable FRenderAssetOwnerStreamingState StreamingState;
};

#undef UE_API
