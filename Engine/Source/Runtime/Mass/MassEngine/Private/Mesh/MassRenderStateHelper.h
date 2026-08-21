// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/EntityHandle.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "PSOPrecacheValidation.h"
#include "Templates/SharedPointer.h"

#include "MassRenderStateHelper.generated.h"

struct FMassRenderStateFragment;
struct FMassEntityManager;
class UActorComponent;
class FSceneInterface;
struct FMassRenderStateHelper;
class FRegisterComponentContext;
struct FMassDestroyRenderStateContext;

enum class EMassSceneProxyCreationError
{
	None,
	WaitingPSOs,
	InvalidMesh
};

/**
 * Fragment holding the render state
 */
USTRUCT()
struct FMassRenderStateFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassRenderStateFragment() = default;

	/**
	 * Steals the helper so its destruction can be deferred.
	 * The render scene holds a raw pointer to the helper's PrimitiveSceneData for as long as the removed FPrimitiveSceneInfo lives,
	 * which outlasts the removal render command itself, so ordering the release behind a render command is not sufficient.
	 * Hand the returned reference to the deferred-cleanup fence instead (see UMassDestroyRenderStateProcessor::Execute).
	 * That fence narrows the window rather than closing it - the FPrimitiveSceneInfo is not destroyed until the next FScene::Update,
	 * which the cleanup flush does not run - so do not treat it as a guarantee; the call site documents what remains.
	 */
	TSharedPtr<FMassRenderStateHelper> ReleaseRenderStateHelper();

	template<typename T = FMassRenderStateHelper>
	const T& GetRenderStateHelper() const requires TIsDerivedFrom<T, FMassRenderStateHelper>::Value
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		// @Todo find a better way of doing this unsafe cast, Instanced struct are not possible du to atomics member variables
		return static_cast<T&>(*RenderStateHelper);
	}

	template<typename T = FMassRenderStateHelper>
	T& GetRenderStateHelper() requires TIsDerivedFrom<T, FMassRenderStateHelper>::Value
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		// @Todo find a better way of doing this unsafe cast, Instanced struct are not possible du to atomics member variables
		return static_cast<T&>(*RenderStateHelper);
	}

	template<typename T, typename... TArgs>
	T* CreateRenderStateHelper(TArgs&&... InArgs) requires TIsDerivedFrom<T, FMassRenderStateHelper>::Value
	{
		checkf(!RenderStateHelper, TEXT("Render State Helper already exist"));
		TSharedPtr<T> CreatedRenderState = MakeShared<T>(Forward<TArgs>(InArgs)...);
		RenderStateHelper = CreatedRenderState;
		return CreatedRenderState.Get();
	}

private:
	TSharedPtr<FMassRenderStateHelper> RenderStateHelper = nullptr;

};

template<>
struct TMassFragmentTraits<FMassRenderStateFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/**
 * Base helper to handle all the communication to the renderer from Mass.
 * Shared-from-this so the PSO precache completion task holds a weak reference across the helper's destruction.
 * Pin only guarantees the helper OBJECT is alive, not its entity.
 * The destroy path keeps released helpers alive until the render thread drains,
 * so the continuation may run against a dead EntityHandle;
 * it is safe only because it checks plain proxy-state members before any entity access.
 */
struct FMassRenderStateHelper : public TSharedFromThis<FMassRenderStateHelper>
{
public:

	FMassRenderStateHelper(FMassEntityHandle InEntityHandle, TNotNull<FMassEntityManager*> InEntityManager);
	virtual ~FMassRenderStateHelper() = default;

	virtual void MarkRenderStateDirty();
	virtual bool IsRenderStateDirty() const;
	bool IsRenderStateDelayed() const;
	virtual bool IsRenderStateCreated() const;
	virtual bool ShouldCreateRenderState() const;
	virtual void CreateRenderState(FRegisterComponentContext* Context);
	virtual void DestroyRenderState(FMassDestroyRenderStateContext* Context);
	virtual void UpdateVisibility();
	virtual void MarkPrecachePSOsRequired();
	virtual void PrecachePSOs();
	virtual void InvalidatePSOPrecache();
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted);
#endif

	virtual UWorld* GetWorld() const;
	virtual FSceneInterface* GetScene() const;

	FMassEntityManager& GetEntityManager() const;

protected:
	FMassEntityHandle EntityHandle;
	TSharedRef<FMassEntityManager> EntityManager;

	const FMassRenderStateFragment& GetRenderStateFragment() const;
	FMassRenderStateFragment& GetMutableRenderStateFragment();

	enum class EProxyCreationState : uint8
	{
		None, // Constructed/Initialized
		Creating, // Actively creating the proxy
		Created, // Proxy is now created
		Delayed // Proxy creation delayed (used when PSO precaching is not ready when creating proxy)
	};

	EProxyCreationState ProxyState = EProxyCreationState::None;
	bool bRenderStateDirty = false;
};