// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "RHIFwd.h"

class FSceneViewStateInterface;

/**
 * Class used to reference an FSceneViewStateInterface that allows destruction and recreation of all FSceneViewStateInterface's when needed.
 * This is used to support reloading the renderer module on the fly.
 */
class FSceneViewStateReference
{
public:
	FSceneViewStateReference() = default;
	ENGINE_API ~FSceneViewStateReference();

	/** Allocates the Scene view state. */
	ENGINE_API void Allocate(EShaderPlatform InShaderPlatform);

	UE_DEPRECATED(6.0, "Use the EShaderPlatform Allocate overload; a feature level no longer uniquely identifies a shader platform.")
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

	FSceneViewStateInterface* GetReference()
	{
		return Reference;
	}

private:
	/** The renderer's view state. */
	FSceneViewStateInterface* Reference = nullptr;

	/** View state we borrow shared origin state from, or null. Set by ShareOrigin() before Allocate(). */
	FSceneViewStateReference* ShareOriginTarget = nullptr;

	/** Number of other view states that share this view state's origin. */
	int32 ShareOriginRefCount = 0;

	void AllocateInternal(EShaderPlatform InShaderPlatform);
};
