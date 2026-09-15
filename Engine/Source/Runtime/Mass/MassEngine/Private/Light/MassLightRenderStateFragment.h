// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightComponentId.h"
#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTypeTraits.h"

#include "MassLightRenderStateFragment.generated.h"

class FLightSceneProxy;
struct FMassDestroyRenderStateContext;
struct FMassLocalLightRenderStateHelper;

/**
 * Derived render state of one light entity.
 *
 * Private on purpose: UMassLightSetupRenderStateProcessor builds it from the authored fragments and nothing else may author it.
 * A bare one, added without a helper, would reach the create and destroy passes and fail their checks.
 *
 * The two words the hot passes need live inline: the create gate and the live proxy.
 * UMassCreateLightRenderStateProcessor and UMassLightDestroyProxyProcessor stream this column and never chase the helper pointer.
 * The helper owns the full FLocalLightSceneProxyDesc, cold state touched only when the desc is rebuilt.
 *
 * @Todo: like the mesh original, the helper is reached through an unchecked static_cast rather than an FInstancedStruct.
 */
USTRUCT()
struct FMassLightRenderStateFragment : public FMassFragment
{
	GENERATED_BODY()

	/**
	 * The live proxy, null until the create pass adds it and again after a destroy.
	 * Owned by the scene once added: FLightSceneInfo deletes it after the render thread drains the removal.
	 */
	FLightSceneProxy* SceneProxy = nullptr;

	/**
	 * Whether the light gets a proxy: the authored fragments describe one that renders and the process can render.
	 * The fragment half is FMassLocalLightRenderStateHelper::ComputeShouldCreateRenderState.
	 * FApp::CanEverRender covers servers and commandlets, whose FNullScene would accept the proxy and drop it on the floor.
	 * Cached here so the create pass gates without streaming the cold FMassLightFragment.
	 */
	bool bShouldCreateRenderState = false;

	/**
	 * Assigned once at setup and kept for the entity's whole lifetime, across proxy recreates and helper rebuilds alike.
	 * FLightSceneProxy's constructor asserts it is valid.
	 */
	FLightComponentId LightComponentId;

	template<typename T = FMassLocalLightRenderStateHelper>
	const T& GetRenderStateHelper() const requires TIsDerivedFrom<T, FMassLocalLightRenderStateHelper>::Value
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		return static_cast<const T&>(*RenderStateHelper);
	}

	template<typename T = FMassLocalLightRenderStateHelper>
	T& GetRenderStateHelper() requires TIsDerivedFrom<T, FMassLocalLightRenderStateHelper>::Value
	{
		checkf(RenderStateHelper, TEXT("Expecting the ptr to be set"));
		return static_cast<T&>(*RenderStateHelper);
	}

	template<typename T, typename... TArgs>
	T* CreateRenderStateHelper(TArgs&&... InArgs) requires TIsDerivedFrom<T, FMassLocalLightRenderStateHelper>::Value
	{
		checkf(!RenderStateHelper, TEXT("Render state helper already exists"));
		TSharedPtr<T> CreatedRenderState = MakeShared<T>(Forward<TArgs>(InArgs)...);
		RenderStateHelper = CreatedRenderState;
		return CreatedRenderState.Get();
	}

	/**
	 * Drops the helper as soon as the removal has been queued.
	 * Unlike the primitive path this needs no deferred cleanup fence.
	 * FLightSceneProxy copies every field out of the desc in its constructor and retains no pointer into the helper.
	 */
	void ResetRenderStateHelper()
	{
		RenderStateHelper.Reset();
	}

	/**
	 * Queues the live proxy for removal through InContext and forgets it; a no-op without one.
	 * The scene owns the proxy from the moment it was added, so nothing is deleted here.
	 */
	void ReleaseSceneProxy(FMassDestroyRenderStateContext& InContext);

private:
	TSharedPtr<FMassLocalLightRenderStateHelper> RenderStateHelper = nullptr;
};

/** The TSharedPtr makes the fragment non-trivially copyable; a raw memcpy still relocates it correctly since the control block is heap-side. */
template<>
struct TMassFragmentTraits<FMassLightRenderStateFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};
