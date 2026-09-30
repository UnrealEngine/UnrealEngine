// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_RunAnimNodeWithDebugSerialization.h"

#include "AnimNode/UAFAnimNodeSnapshotFile.h"
#include "Misc/MemStack.h"
#include "Module/AnimNextModuleContextData.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeConfig.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFNetArchive.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAFLogging.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_RunAnimNodeWithDebugSerialization)

namespace UE::UAF::Private
{
	// Both halves take ExecuteContext because UAF_RIGUNIT_LOG reports through it
	static bool CaptureAnimNodeState(FAnimNextExecuteContext& ExecuteContext, const FUAFAnimNodeDescEx& InAnimNode, const FRunAnimNodeWorkData_v2& WorkData, FUAFAnimNodeStateSnapshot& OutSnapshot, bool bSaveToFile, const FString& InFilePath)
	{
		FUAFAnimNode* RootNode = WorkData.AnimNodeInstance.GetReference();
		if (RootNode == nullptr)
		{
			UAF_RIGUNIT_LOG(Warning, TEXT("Run Anim Node With Debug Serialization has no anim node tree to capture. The update it just ran built nothing, so there is no state to take."));
			return false;
		}

		OutSnapshot.NodeData.Reset();
		FUAFNetArchive Writer(OutSnapshot.NodeData, true);
		SaveAnimNodeState(Writer, *RootNode);

		return !bSaveToFile || SaveAnimNodeSnapshotToFile(ExecuteContext, OutSnapshot, InFilePath);
	}

	/**
	 * Replaces the tree the unit runs with one rebuilt from a snapshot.
	 *
	 * Cloning and releasing the outgoing tree both need a live update context, and Run Anim Node's is a
	 * local of its own execute, so this stands one up around the swap. Destroying the outgoing tree here is
	 * safe because it has not pre-updated against this context (see FUAFAnimNode::QueueForDestruction).
	 */
	static bool RestoreAnimNodeState(FAnimNextExecuteContext& ExecuteContext, FRunAnimNodeWorkData_v2& WorkData, TArray<TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>>& RestoredDescs, FUAFAnimNodeStateSnapshot& InSnapshot, bool bLoadFromFile, const FString& InFilePath)
	{
		// Declared out here because the reader below holds the bytes it is handed by reference
		FUAFAnimNodeStateSnapshot FileSnapshot;
		if (bLoadFromFile && !LoadAnimNodeSnapshotFromFile(ExecuteContext, InFilePath, FileSnapshot))
		{
			return false;
		}

		FUAFAnimNodeStateSnapshot& StateSnapshot = bLoadFromFile ? FileSnapshot : InSnapshot;
		if (!StateSnapshot.IsValid())
		{
			UAF_RIGUNIT_LOG(Warning, TEXT("Run Anim Node With Debug Serialization was asked to restore an empty snapshot."));
			return false;
		}

		const FAnimNextModuleContextData& ModuleContextData = ExecuteContext.GetContextData<FAnimNextModuleContextData>();
		FAnimNextModuleInstance& ModuleInstance = ModuleContextData.GetModuleInstance();

		if (WorkData.GCReferences == nullptr)
		{
			// Restoring on the first update is legitimate. Run Anim Node keeps a collector it finds standing.
			WorkData.GCReferences = MakeShared<FUAFAnimNodeReferenceCollector>();
		}

		TArray<TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>> LoadedDescs;
		{
			// Construction allocates from the mem stack, hence the mark
			FMemMark MemMark(FMemStack::Get());
			FUAFAnimGraphUpdateContext Context(ModuleContextData.GetObject(), &ModuleInstance, *WorkData.GCReferences, 0.0f);

			FUAFNetArchive Reader(StateSnapshot.NodeData, false);

			FUAFAnimNodePtr ClonedRoot = CloneAnimNodeTree(Reader, Context, LoadedDescs);
			if (!ClonedRoot.IsValid())
			{
				return false;
			}

			WorkData.AnimNodeInstance = MoveTemp(ClonedRoot);

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
			// The rebuilt tree has no clusters yet, so let the update below build them from scratch
			WorkData.bUsingClusters = false;
#endif
		}

		// Only once the context is gone, since that destroys the outgoing tree, which may point into these
		RestoredDescs = MoveTemp(LoadedDescs);

		return true;
	}
}

FRigUnit_RunAnimNodeWithDebugSerialization_Execute()
{
	using namespace UE::UAF;

	bSuccess = true;

	if (bRestore && !Private::RestoreAnimNodeState(ExecuteContext, WorkData, RestoredDescs, Snapshot, bLoadFromFile, FilePath))
	{
		bSuccess = false;
	}

	FRigUnit_RunAnimNode_v2::StaticExecute(ExecuteContext, AnimNode, AttributeSet, Result, WorkData);

	if (bCapture && !Private::CaptureAnimNodeState(ExecuteContext, AnimNode, WorkData, Snapshot, bSaveToFile, FilePath))
	{
		Snapshot.NodeData.Reset();
		bSuccess = false;
	}
}
