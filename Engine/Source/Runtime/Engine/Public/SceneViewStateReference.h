// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "RHIFwd.h"
#include "UObject/WeakObjectPtr.h"

class UWorld;
class FSceneViewStateInterface;
class FReferenceCollector;
struct FSceneViewInitOptions;

/**
 * Class used to reference an FSceneViewStateInterface that allows destruction and recreation of all FSceneViewStateInterface's when needed.
 * This is used to support reloading the renderer module on the fly.
 */
class FSceneViewStateReference
{
public:
	FSceneViewStateReference() = default;
	ENGINE_API FSceneViewStateReference(FSceneViewStateReference&& Other);
	ENGINE_API ~FSceneViewStateReference();

	/** Bind this reference to the specified world. Can be used to create or re-create the reference, this is tracked internally. See GetForWorld for ShareOrigin. */
	ENGINE_API void SetWorld(UWorld* InWorld, FSceneViewStateReference* ShareOrigin = nullptr);

	/**
	 * Get the reference to the state for the specified world. Binds the reference to this world as well.
	 * This can cause re-creation if the reference was previously bound to a different world.
	 *
	 * ShareOrigin optionally names another reference whose origin state this one shares (for example, the first face of a cube map),
	 * saving memory and performance. Sharing can't be nested. If the origin's state is re-created, this state is re-created against
	 * the new origin on its next call, so callers must pass the same ShareOrigin every time they fetch a given reference.
	 */
	ENGINE_API FSceneViewStateInterface* GetForWorld(UWorld* InWorld, FSceneViewStateReference* ShareOrigin = nullptr);

	UE_DEPRECATED(6.0, "Use SetWorld, a UWorld is now required.")
	ENGINE_API void Allocate(ERHIFeatureLevel::Type FeatureLevel);

	UE_DEPRECATED(6.0, "Pass the share origin to GetForWorld instead.")
	ENGINE_API void ShareOrigin(FSceneViewStateReference* Target);

	/** Destroys the Scene view state. */
	ENGINE_API void Destroy();

	/** Add references to game objects to the collector. */
	ENGINE_API void AddReferencedObjects(FReferenceCollector& Collector);

	/** Cleanup game object references. */
	ENGINE_API void ClearObjectReferences(FStringView PackagePrefix = {});

	/** Reset some state to make the rendering more deterministic. Debug only. */
	ENGINE_API void ResetViewState_Debug();

	UE_DEPRECATED(6.0, "GetReference is no longer allowed, please use another accessor.")
	FSceneViewStateInterface* GetReference()
	{
		return Reference;
	}

private:
	/** The renderer's view state. */
	FSceneViewStateInterface* Reference = nullptr;

	/** World our reference was allocated for. Weak so that a new world allocated at a recycled address is still detected as a change. */
	TWeakObjectPtr<const UWorld> CachedWorld_DontAccess;

	/** View key of the origin state that Reference was allocated against, or 0 if it doesn't share an origin. */
	uint32 ShareOriginViewKey = 0;
};
