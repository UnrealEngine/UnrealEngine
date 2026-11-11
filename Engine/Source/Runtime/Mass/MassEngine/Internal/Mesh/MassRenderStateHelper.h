// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Containers/ArrayView.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/EntityHandle.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/NameTypes.h"

#include "MassRenderStateHelper.generated.h"

#define UE_API MASSENGINE_API

class FSceneInterface;
class UScriptStruct;
class UWorld;
struct FMassCreateRenderStateContext;
struct FMassDestroyRenderStateContext;
struct FMassEntityManager;
struct FMassRenderStateHelper;
struct FMassUpdateRenderStateContext;

namespace UE::Mass::Signals
{
	/** The entity-wide primitive rebuild sweep, raised by FMassPrimitiveRenderStateHelper::InvalidateRenderState. */
	inline const FName RenderStateDirty = FName(TEXT("RenderStateDirty"));
} // UE::Mass::Signals

enum class EMassSceneProxyCreationError
{
	None,
	WaitingPSOs,
	InvalidMesh
};

/**
 * The authored changes a render state can be told about, one bit per signal the render-state passes subscribe to.
 * UE::MassEngine::RenderState::GetChangeForSignal maps the signal names onto these bits.
 * A helper declares the bits it acts on through FMassRenderStateHelper::GetHandledChanges and never sees the others.
 * RenderStateDirty is the exception by design: it is the entity-wide primitive rebuild sweep, so every primitive kind on the entity handles it.
 */
enum class EMassRenderStateChange : uint16
{
	None = 0,
	Transform = 1 << 0,
	Mesh = 1 << 1,
	MeshVisualProperty = 1 << 2,
	Selection = 1 << 3,
	LevelEditingState = 1 << 4,
	RenderStateDirty = 1 << 5,
	LightDynamicProperty = 1 << 6,
	LightRenderStateInvalidated = 1 << 7,
	EditorSpriteVisualization = 1 << 8,
	DecalVisualProperty = 1 << 9,
	DecalRenderStateInvalidated = 1 << 10,
};
ENUM_CLASS_FLAGS(EMassRenderStateChange);

/** What the create pass does with an entity after FMassRenderStateHelper::TryCreateRenderState. */
enum class EMassRenderStateCreateResult : uint8
{
	/**
	 * Nothing is left to do, whether a proxy was added or none is wanted:
	 * the entity gets the kind's created tag (GetSceneProxyCreatedTagType) and leaves the create query.
	 */
	Done,
	/**
	 * Creation waits on something outside Mass, PSO precaching for one:
	 * the entity stays untagged and is examined again next pass.
	 */
	Pending,
	/** The entity has nothing left to present and no other owner: the create pass destroys it. */
	DestroyEntity,
};

/** What the dirty pass does with an entity after FMassRenderStateHelper::ApplyChanges. */
enum class EMassRenderStateApplyResult : uint8
{
	/** The live proxy took the change in place, or there was nothing to push. */
	Applied,
	/**
	 * The proxy takes the change at construction only:
	 * the dirty pass destroys it and clears the kind's created tag for the next create pass.
	 */
	RebuildProxy,
};

/**
 * Base of the fragments through which an entity carries render state.
 * Never added to an entity itself: each kind of render state derives its own fragment type,
 * which is how kinds coexist on one entity (a SceneGraph entity can carry a mesh, a light and, in the editor, a sprite)
 * and how the generic passes query one kind at a time.
 * Nothing queries this base type and no derived type adds a member, which each derived type asserts on its size.
 * The C++ inheritance only shares the helper pointer and its accessors, and lets a pass view any kind's column through this type.
 * Each kind derives its own and names it in its binding (FMassRenderStateBinding::RenderStateFragmentType).
 * FMassPrimitiveRenderStateFragment below is the primitive kinds'.
 * A kind's setup adds its fragment holding a helper.
 * A bare one would fail the checks in every pass.
 */
USTRUCT()
struct FMassRenderStateFragmentBase : public FMassFragment
{
	GENERATED_BODY()

	FMassRenderStateFragmentBase() = default;

	/**
	 * Steals the helper so its destruction can be deferred.
	 * The render scene holds a raw pointer to a primitive helper's PrimitiveSceneData
	 * for as long as the removed FPrimitiveSceneInfo lives,
	 * which outlasts the removal render command itself, so ordering the release behind a render command is not sufficient.
	 * Hand the returned reference to the deferred-cleanup fence instead (see UMassDestroyRenderStateProcessor::Execute).
	 * That fence narrows the window rather than closing it - the FPrimitiveSceneInfo is not destroyed until the next FScene::Update,
	 * which the cleanup flush does not run - so do not treat it as a guarantee; the call site documents what remains.
	 */
	UE_API TSharedPtr<FMassRenderStateHelper> ReleaseRenderStateHelper();

	bool HasRenderStateHelper() const
	{
		return RenderStateHelper.IsValid();
	}

	template<UE::CDerivedFrom<FMassRenderStateHelper> T = FMassRenderStateHelper>
	const T& GetRenderStateHelper() const
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		// The fragment type is the kind, so the helper it holds is the kind's helper.
		// Instanced structs are not an option because of the atomic members.
		return static_cast<T&>(*RenderStateHelper);
	}

	template<UE::CDerivedFrom<FMassRenderStateHelper> T = FMassRenderStateHelper>
	T& GetRenderStateHelper()
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		return static_cast<T&>(*RenderStateHelper);
	}

	template<UE::CDerivedFrom<FMassRenderStateHelper> T, typename... TArgs>
	T* CreateRenderStateHelper(TArgs&&... InArgs)
	{
		checkf(!RenderStateHelper, TEXT("Render State Helper already exist"));
		TSharedPtr<T> CreatedRenderState = MakeShared<T>(Forward<TArgs>(InArgs)...);
		RenderStateHelper = CreatedRenderState;
		return CreatedRenderState.Get();
	}

private:
	TSharedPtr<FMassRenderStateHelper> RenderStateHelper = nullptr;
};

/**
 * The TSharedPtr makes the fragment non-trivially copyable.
 * A raw memcpy still relocates it correctly since the control block is heap-side.
 */
template<>
struct TMassFragmentTraits<FMassRenderStateFragmentBase> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/**
 * The render state of an entity presenting one primitive:
 * a static mesh, or the instanced static mesh of an ISM group entity.
 * Holds an FMassPrimitiveRenderStateHelper,
 * beside the FMassRenderPrimitiveFragment and mesh desc fragments the mesh path derives with it.
 */
USTRUCT()
struct FMassPrimitiveRenderStateFragment : public FMassRenderStateFragmentBase
{
	GENERATED_BODY()
};

template<>
struct TMassFragmentTraits<FMassPrimitiveRenderStateFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/** The generic passes view every kind's fragment through the base type, so a derived fragment must add no members. */
static_assert(sizeof(FMassPrimitiveRenderStateFragment) == sizeof(FMassRenderStateFragmentBase)
	, "FMassPrimitiveRenderStateFragment must not add members to FMassRenderStateFragmentBase");

/**
 * One kind of render state, owned by the entity's render-state fragment and driven by the generic render-state passes.
 *
 * The passes know nothing about kinds: UMassCreateRenderStateProcessor, UMassRenderStateDirtyUpdateProcessor
 * and UMassDestroyRenderStateProcessor call this contract on whatever helper a render-state fragment holds.
 * Everything kind-specific,
 * from how the scene proxy is built to which changes the live proxy takes in place, is behind it.
 * A helper reads the entity's authored fragments by handle through the entity manager.
 * The derived fragments its setup added are present by the time any pass runs.
 *
 * Shared-from-this so the PSO precache completion task holds a weak reference across the helper's destruction.
 * Pin only guarantees the helper OBJECT is alive, not its entity.
 * The destroy path keeps released helpers alive until the render thread drains,
 * so the continuation may run against a dead EntityHandle;
 * it is safe only because it checks plain proxy-state members before any entity access.
 *
 * Every virtual is exported, not just the ones a derived class calls:
 * a subclass built in another module emits its own vtable, which references the base implementation of every slot it does not override.
 */
struct FMassRenderStateHelper : public TSharedFromThis<FMassRenderStateHelper>
{
public:
	UE_API FMassRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager);
	virtual ~FMassRenderStateHelper() = default;

	/**
	 * Adds the proxy to the scene when the state calls for one, batching through Context.
	 * The create pass calls this on every entity of the kind not yet carrying the kind's created tag,
	 * so answering Done for a state that already has its proxy must be cheap.
	 */
	virtual EMassRenderStateCreateResult TryCreateRenderState(FMassCreateRenderStateContext& Context) = 0;

	/**
	 * Re-derives the render state from the entity's authored fragments for Changes,
	 * and pushes what the live proxy takes in place through Context.
	 * Returns RebuildProxy when the rest needs a proxy rebuild.
	 * The dirty pass then destroys the proxy and clears the created tag.
	 */
	virtual EMassRenderStateApplyResult ApplyChanges(EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context) = 0;

	/**
	 * Removes the proxy from the scene, through Context when one is given and directly otherwise.
	 */
	virtual void DestroyRenderState(FMassDestroyRenderStateContext* Context) = 0;

	virtual bool IsRenderStateCreated() const = 0;

	/**
	 * Destroys the live proxy now and clears the created tag,
	 * so the next create pass rebuilds it (see UE::MassEngine::Mesh::RefreshAllRenderStateEntities).
	 * Whether a kind without a live proxy also clears its tag is the kind's call: the light does, the primitive kinds do not.
	 * For engine-wide invalidations no signal carries, such as a shader-map recompile completing.
	 * Synchronous on purpose: the caller may be reacting to a recompile the live proxy must not dispatch through again.
	 */
	virtual void InvalidateRenderState(FMassDestroyRenderStateContext* Context) = 0;

	/**
	 * The changes this kind acts on.
	 * The dirty pass hands a helper only these bits, so a light's radiance change never touches the sprite beside it.
	 */
	virtual EMassRenderStateChange GetHandledChanges() const = 0;

	/**
	 * The tag marking that this kind's create pass has run on the entity.
	 * It is the one the kind's binding names (FMassRenderStateBinding::SceneProxyCreatedTagType).
	 * One per kind because kinds coexist on one entity:
	 * a kind still Pending must not leave the create query because another kind finished,
	 * and a rebuild of one kind must not re-run the others.
	 */
	virtual TNotNull<const UScriptStruct*> GetSceneProxyCreatedTagType() const = 0;

	/**
	 * Called by FMassRenderStateFragmentBase::ReleaseRenderStateHelper right before the helper is handed off for deferred deletion.
	 * It drops every external registration that points back at the helper.
	 * Afterwards GetStaticMesh answers nullptr for the editor object-cache drain.
	 * The other getters still resolve the entity's fragments.
	 */
	UE_API virtual void OnReleased();

	UE_API virtual UWorld* GetWorld() const;
	UE_API virtual FSceneInterface* GetScene() const;

	UE_API FMassEntityManager& GetEntityManager() const;

	FMassEntityHandle GetEntityHandle() const
	{
		return EntityHandle;
	}

protected:
	/**
	 * Clears the kind's created tag: deferred inside a processing window, immediately outside one.
	 * InvalidateRenderState can be reached from engine callbacks outside any Mass processing window
	 * (FStaticMeshCompilingManager -> PostStaticMeshCompilation for one),
	 * where nothing is guaranteed to flush a deferred command.
	 * Removing the tag synchronously there is what keeps the recreate from being lost.
	 */
	UE_API void RemoveSceneProxyCreatedTag();

	FMassEntityHandle EntityHandle;
	TSharedRef<FMassEntityManager> EntityManager;
};

namespace UE::MassEngine::RenderState
{
	/** The signal names the dirty pass subscribes to, editor-only ones included only in editor builds. */
	UE_API TConstArrayView<FName> GetSubscribedSignals();

	/**
	 * The change bit a signal stands for.
	 * None for a signal the render-state passes do not subscribe to.
	 */
	UE_API EMassRenderStateChange GetChangeForSignal(FName SignalName);
}

#undef UE_API
