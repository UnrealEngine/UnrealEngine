// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "RHIFwd.h"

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

	/** Bind this reference to the specified world. Can be used to create or re-create the reference, this is tracked internally. */
	ENGINE_API void SetWorld(UWorld* InWorld);

	/** Get the reference to the state for the specified world. Binds the reference to this world as well.
	    This can cause re-creation if the reference was previously bound to a different world. */
	ENGINE_API FSceneViewStateInterface* GetForWorld(UWorld* InWorld);

	UE_DEPRECATED(6.0, "Use SetWorld, a UWorld is now required.")
	ENGINE_API void Allocate(ERHIFeatureLevel::Type FeatureLevel);

	/**
	  * Mark that a view state shares an origin with another view state, allowing sharing of some internal state, saving memory and performance.
	  * Typically used for cube map faces.  Must be called before "Allocate" is called on the source view state (best practice is to call
	  * immediately after creating the view state).  Multiple view states can point to the same shared origin (for example, the first face of a
	  * cube map), but sharing can't be nested.  Sharing view states must be destroyed before the Target is destroyed.
	  */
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

	/** Internal pointer for tracking which World our reference belongs to, isn't accessed. */
	const UWorld* CachedWorld_DontAccess = nullptr;

	/** View state we borrow shared origin state from, or null. Set by ShareOrigin() before Allocate(). */
	FSceneViewStateReference* ShareOriginTarget = nullptr;

	/** Number of other view states that share this view state's origin. */
	int32 ShareOriginRefCount = 0;

	void AllocateInternal(UWorld* InWorld);
};
