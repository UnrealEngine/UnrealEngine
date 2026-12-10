// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "RenderGraphDefinitions.h"
#include "RHIGPUReadback.h"
#include "SkinningSceneExtensionInterface.h"

class FSkeletalMeshObject;

namespace UE::SkinnedGeometry
{
	inline constexpr uint32 NumReadFloatsPerVertex = 14;

	/**
	 * Adds a pass that reads NumVertices vertices of the geometry through SkinnedGeometry.ush. Per vertex: the resolved source, position,
	 * previous position, tangent X (xyz) and tangent Z (xyzw).
	 */
	FRDGBufferRef AddReadPass(FRDGBuilder& GraphBuilder, const FSkinnedGeometry& Geometry, uint32 NumVertices);

	class FReadbacks
	{
	public:
		void Request(const FSkeletalMeshObject* MeshObject, TFunction<void(FReadback&&)>&& OnReadback);

		/**
		 * Completes finished readbacks and reads the requests of this renderer. Runs after the frame's skinning.
		 * GetGeometry returns an invalid geometry for mesh objects the scene no longer registers.
		 */
		void Update(FRDGBuilder& GraphBuilder, TFunctionRef<FSkinnedGeometry(const FSkeletalMeshObject*)> GetGeometry);

	private:
		struct FRequest
		{
			TFunction<void(FReadback&&)> OnReadback;
			const FSkeletalMeshObject* MeshObject = nullptr;
		};

		struct FPending
		{
			TUniquePtr<FRHIGPUBufferReadback> GPUReadback;
			TFunction<void(FReadback&&)> OnReadback;
			FReadback Result;
			uint32 NumVertices = 0;
		};

		TArray<FRequest> Requests;
		TArray<FPending> Pending;
		uint64 LastUpdateFrame = MAX_uint64;
	};
}

#endif
