// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/MeshDeformerInstance.h"
#include "Containers/StaticArray.h"
#include "OptimusDeformerInstance.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"

class FRDGBuilder;
class FScene;
class FSceneInterface;
class FSkeletalMeshObject;

/**
 * Scene extension that tracks per-component deformer state on the render thread.
 * Entries are created on demand when MarkDeformed is called and removed via
 * PreSceneUpdate when primitives leave the scene.
 */
class FOptimusSkinnedMeshTrackingExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(OPTIMUSCORE_API, FOptimusSkinnedMeshTrackingExtension);

public:
	/** Output buffers one execution group wrote this frame, with the graph enqueue that wrote each buffer last. */
	struct FRecordedOutputs
	{
		void Record(EMeshDeformerOutputBuffer InBuffers, FOptimusGraphInvocation Writer);

		/** Returns the recorded buffers, except those that Reader's graph wrote last in an earlier enqueue. */
		EMeshDeformerOutputBuffer GetReadableBuffers(FOptimusGraphInvocation Reader) const;

		EMeshDeformerOutputBuffer GetWrittenBuffers() const;

		TStaticArray<FOptimusGraphInvocation, 3> Writers;
	};

	struct FComponentData
	{
		FRecordedOutputs EndOfFrameUpdateOutputs;
		FRecordedOutputs BeginInitViewsOutputs;
		uint32 DeformedFrame = 0;
		int8 LastLodIndex = INDEX_NONE;
	};

	using ISceneExtension::ISceneExtension;

	//~ ISceneExtension interface
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/**
	 * RT: Mark a component as deformed by Optimus. 
	 * Adds a RDG pass to make sure the passthrough vertex factory bind to buffers allocated by Optimus.
	 * Also keeps track of the deformer geometry buffers that Optimus writes to during the dispatch of each execution group
	 */
	static void MarkDeformed(
		FRDGBuilder& GraphBuilder, 
		FSceneInterface* SceneInterface, 
		FPrimitiveComponentId ComponentId, 
		FSkeletalMeshObject* MeshObject,
		EMeshDeformerOutputBuffer OutputBuffers, 
		FName ExecutionGroup,
		FOptimusGraphInvocation Writer
		);

	/**
	 * RT: Returns which deformer output buffers are safe to read for a given component.
	 * For primary component reads (bIsPrimaryComponent=true), all recorded output buffers are returned
	 * since deformer instances on the same component are dispatched sequentially.
	 * For secondary component reads, only output buffers from execution groups that dispatched earlier
	 * than the reader's execution group are returned — same-group cross-component reads are excluded
	 * because their relative dispatch order is not guaranteed.
	 * Buffers that Reader's graph wrote last in an earlier enqueue are never returned.
	 */
	static EMeshDeformerOutputBuffer GetReadableDeformedBuffers(
		FSceneInterface* SceneInterface, 
		FPrimitiveComponentId ComponentId,
		FName ReaderExecutionGroup, 
		bool bIsPrimaryComponent,
		FOptimusGraphInvocation Reader);

private:
	class FUpdater;

	static FOptimusSkinnedMeshTrackingExtension* Get(FSceneInterface* SceneInterface);

	/** Map of component ID → tracking data. Accessed only on RT. */
	TMap<FPrimitiveComponentId, FComponentData> ComponentDataMap;
};
