// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectPtr.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class USkeletalMesh;

namespace UE::MassCharacters
{
	struct FUnifiedBoneMapConversionData;

	/** Owns private skin-weight buffers and keeps the mesh alive until conversion is finalized. */
	class FUnifiedBoneMapConversionTask
	{
	public:
		UE_API ~FUnifiedBoneMapConversionTask();

		/** Use this task as a prerequisite before finalizing on the game thread. */
		UE_API const UE::Tasks::FTask& GetTask() const;

	private:
		friend struct SkeletalMeshUtils;

		FUnifiedBoneMapConversionTask();
		UE_NONCOPYABLE(FUnifiedBoneMapConversionTask);

		TUniquePtr<FUnifiedBoneMapConversionData> Data;
		UE::Tasks::FTask Task;
	};

	/** Utilities to help use SkeletalMeshes with MassCharacter */
	struct SkeletalMeshUtils
	{
		/**
		 * Generates a unified bone map and converts skin weight indices at runtime for a set of SkeletalMeshes.
		 * Meshes may be skipped if render data is missing or does not have CPU access.
		 * NOTE: This only modifies runtime data. To persist the unified bone map, enable "Optimize For Instancing" in the mesh's build settings.
		 */
		UE_API static void ConvertToUnifiedBoneMap(TArrayView<TObjectPtr<USkeletalMesh>> Meshes);

		/**
		 * Launches an async task to convert the mesh to a unified bone map. Expected to be called on the GameThread.
		 * Returns null for meshes that the synchronous conversion would skip.
		 * Render data must remain unchanged until finalization; the instance keeps the mesh alive.
		 */
		[[nodiscard]] UE_API static TSharedPtr<FUnifiedBoneMapConversionTask> StartConvertToUnifiedBoneMap(USkeletalMesh* Mesh);

		/**
		 * Takes the result of a set of finished async tasks and applies them to their meshes. Updates all components using the meshes as well.
		 * Waits for unfinished tasks.
		 */
		UE_API static void FinalizeConvertToUnifiedBoneMap(TArrayView<TSharedPtr<FUnifiedBoneMapConversionTask>> Instances);

		/**
		 * Asynchronously generates a unified bone map and converts skin weight indices at runtime for a set of SkeletalMeshes.
		 * Calls the supplied callback upon completion. Meshes may be skipped if render data is missing or does not have CPU access.
		 * NOTE: This only modifies runtime data. To persist the unified bone map, enable "Optimize For Instancing" in the mesh's build settings.
		 */
		UE_API static void ConvertToUnifiedBoneMapAsync(TArrayView<TObjectPtr<USkeletalMesh>> Meshes, TFunction<void()> CompletionCallback);
	};
}

#undef UE_API
