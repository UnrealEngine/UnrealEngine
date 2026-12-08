// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Hash/xxhash.h"
#include "Math/Vector.h"
#include "Templates/RefCounting.h"

#include <atomic>

class UAmbientLightingVolumeComponent;

/** The proxy state only a new proxy takes: changing it recreates the render state. Holds no texture, only the hash of the source cubemap. */
struct FAmbientLightingVolumeBuildSettings
{
	bool		bCopiesSourceCubemap				= false;
	bool		bSceneCaptureContributesSpecular	= false;
	bool		bSceneCaptureContributesDiffuse		= false;
	float		Brightness							= 1.0f;
	FVector3f	CaptureOffset						= FVector3f::ZeroVector;
	float		SourceCubemapRotation				= 0.0f;

	/** Volumes with equal hashes can share one cubemap array slot and one fill. Zero if ineligible for sharing. */
	FXxHash64	SharedCubemapHash;
	FXxHash64	Guid;

	static ENGINE_API FAmbientLightingVolumeBuildSettings FromComponent(const UAmbientLightingVolumeComponent& Component);
};

/** Render-to-game feedback of one render state, held by the component and by its proxy. */
class FAmbientLightingVolumeViewFeedback : public FRefCountedObject
{
public:
	/**
	 * Last GFrameNumberRenderThread in which any view (non reflection capture) was within CullDistance of the volume.
	 * Written on the render thread, read on the game thread to skip runtime capture updates of volumes culled for every view.
	 */
	std::atomic<uint32> LastFrameWithinCullDistance = 0;

	/** True if a view rendered in the last few frames was within CullDistance, or CullDistance is disabled. Game thread. */
	ENGINE_API bool IsWithinCullDistanceOfAnyViewGT(float CullDistance) const;
};
