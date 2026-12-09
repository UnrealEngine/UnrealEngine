// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/BoxSphereBounds.h"
#include "Misc/Optional.h"
#include "NiagaraDefines.h"

struct FNiagaraScalabilityState;

/**
 * What FNiagaraScalabilityManager needs from whatever owns a managed FNiagaraSystemInstance.
 *
 * Implementations are not required to be UObjects, but they must unregister before being destroyed or 
 * release their system instance.
 */
class INiagaraScalabilityStateProvider
{
public:
	/**
	 * Cull reactions.
	 * bIsScalabilityCull: false means a genuine deactivate that also unregisters, true means the effect is being
	 * culled and should stay registered so it can be woken again.
	 */
	virtual void ScalabilityActivate(bool bReset, bool bIsScalabilityCull) = 0;
	virtual void ScalabilityDeactivate(bool bIsScalabilityCull) = 0;
	virtual void ScalabilityDeactivateImmediate(bool bIsScalabilityCull) = 0;
	virtual void ScalabilitySetPaused(bool bPaused, bool bIsScalabilityCull) = 0;

	/**
	 * Called from the manager's shutdown path, when culling is disabled or the effect type has gone away.
	 * The host must both leave the manager and clear whatever culled state it is holding.
	 */
	virtual void ScalabilityUnregister() = 0;

	/**
	 * World space bounds to cull against.
	 */
	virtual FBoxSphereBounds GetScalabilityBounds() const = 0;

	/**
	 * Preview LOD distance, when the host is overriding it. Read in place of the distance to the nearest view.
	 */
	virtual TOptional<float> GetScalabilityPreviewLODDistance() const { return TOptional<float>(); }

	/** Whether the host currently has a scene proxy, which decides if last render time is meaningful at all. */
	virtual bool HasSceneProxy() const = 0;

	/** Whether the host would be added to the scene. */
	virtual bool ShouldAddToScene() const = 0;

	/**
	 * Last render time, in world time. This is render thread fed scene data, not the instance's script facing
	 * mirror of the same name - the flow is host to instance, so the host is the source.
	 */
	virtual float GetScalabilityLastRenderTime() const = 0;
	virtual void SetScalabilityLastRenderTime(float TimeSeconds) = 0;

	/**
	 * Cull proxy support.
	 */
	virtual bool SupportsCullProxy() const { return false; }
	virtual void CreateScalabilityCullProxy(bool bForce) {}
	virtual void DestroyScalabilityCullProxy() {}

#if WITH_NIAGARA_DEBUGGER
	/**
	 * The manager pushes a copy of its post-update state here for the debugger and the debug HUD, which cannot
	 * read the manager's own array because entries are removed as effects are culled.
	 */
	virtual void SetCachedScalabilityState(const FNiagaraScalabilityState& State) {}
#endif

	/** Identifies this host in FNiagaraScalabilityManager::Dump and in error logs. */
	virtual FString GetScalabilityDebugName() const = 0;

protected:
	// Not held polymorphically - the manager stores hosts alongside their instances and never owns them.
	~INiagaraScalabilityStateProvider() = default;
};
