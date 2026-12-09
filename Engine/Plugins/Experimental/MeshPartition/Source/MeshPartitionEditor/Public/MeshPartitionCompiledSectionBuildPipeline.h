// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionMeshBuilderCommon.h"
#include "MeshPartitionModifierDescriptors.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::MeshPartition
{
class ACompiledSection;
class UMeshPartitionEditorComponent;
struct FTransformerContext;

/**
 * Per-section state machine for the compiled section build pipeline.
 */
class FCompiledSectionBuildPipeline
{
public:
	/** Lifecycle states. Must be declared in lifecycle order. */
	enum class EState : uint8
	{
		/** The mesh build task is in flight. */
		MeshBuildInFlight,
		/** Mesh applied and transformer pipeline launched. */
		TransformersInFlight,
		Completed,
	};

	enum class EResult : uint8
	{
		Building,
		Success,
		Failed,
	};

	enum class EAdvanceMode : uint8
	{
		/** Only transition when the current stage's async work has already completed. */
		Poll,
		/** Block on the current stage's async work, then transition. */
		Blocking,
	};

	struct FParams
	{
		UMeshPartitionEditorComponent* EditorComponent = nullptr;

		/** Existing section actor (e.g. a streamed-in placeholder) to use, or null to spawn a new section. */
		MeshPartition::ACompiledSection* SectionToUse = nullptr;

		/** Build info stamped on the prepared section; also used to resolve the definition and build variant. */
		MeshPartition::FCompiledSectionBuildInfo BuildInfo;

		/**
		 * Modifiers contributing to this section. The pipeline takes ownership, but the caller must
		 * keep the modifiers loaded until the pipeline completes.
		 */
		MeshPartition::FModifierGroup ModifierGroup;

		MeshPartition::FBuildTaskHandle MeshBuildTask;

		/**
		 * Whether the section claims ownership of the built channel texture. True for sections saved
		 * to disk (offline builds); false for transient sections whose channels may come from the
		 * shared in-memory build cache and must stay in the transient package (PIE builds).
		 */
		bool bClaimChannelTextureOwnership = false;
	};

	UE_API explicit FCompiledSectionBuildPipeline(FParams&& InParams);

	FCompiledSectionBuildPipeline(FCompiledSectionBuildPipeline&&) = default;
	FCompiledSectionBuildPipeline& operator=(FCompiledSectionBuildPipeline&&) = default;

	FCompiledSectionBuildPipeline(const FCompiledSectionBuildPipeline&) = delete;
	FCompiledSectionBuildPipeline& operator=(const FCompiledSectionBuildPipeline&) = delete;

	/**
	 * Advances the lifecycle towards the target state, performing as many transitions as the mode
	 * allows. The pipeline may pass the target and reach Completed early when a stage fails or
	 * produces no section (see GetResult()).
	 * Important: Game thread only.
	 * @param InTargetState The state to advance to.
	 * @param InMode Poll to only transition through stages whose async work has already completed,
	 *               Blocking to wait for each stage until the target state is reached.
	 * @return The state after the attempt: InTargetState or Completed when reached, otherwise the
	 *         state of the stage still in flight (Poll mode only).
	 */
	UE_API EState AdvanceToState(const EState InTargetState, const EAdvanceMode InMode);

	/**
	 * Abandons the pipeline: blocks until its in-flight mesh build and transformer tasks have finished (they may reference the
	 * pipeline's modifiers so we must block), then completes it as Failed without applying anything further to the section.
	 * Must be called from the game thread only.
	 */
	UE_API void Cancel();

	EState GetState() const { return State; }
	EResult GetResult() const { return Result; }
	bool IsCompleted() const { return State == EState::Completed; }

	const FString& GetErrorMessage() const { return ErrorMessage; }

	UE_API MeshPartition::ACompiledSection* GetSection() const;

	const MeshPartition::FCompiledSectionBuildInfo& GetBuildInfo() const { return BuildInfo; }

private:
	void ApplyBuiltMesh();
	void PostProcess();
	void Complete(const EResult InResult, FString&& InErrorMessage = FString());

	TWeakObjectPtr<UMeshPartitionEditorComponent> EditorComponent;
	TWeakObjectPtr<MeshPartition::ACompiledSection> Section;
	MeshPartition::FCompiledSectionBuildInfo BuildInfo;
	MeshPartition::FModifierGroup ModifierGroup;
	MeshPartition::FBuildTaskHandle MeshBuildTask;
	TUniquePtr<MeshPartition::FTransformerContext> TransformerContext;

	EState State = EState::MeshBuildInFlight;
	EResult Result = EResult::Building;

	FString ErrorMessage;

	/** True when a section actor existed at launch; losing it while in flight drops the build. */
	bool bReuseSection = false;

	bool bClaimChannelTextureOwnership = false;
};
} // namespace UE::MeshPartition

#undef UE_API
