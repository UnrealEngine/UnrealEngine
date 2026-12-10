// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_STATETREE_TRACE_DEBUGGER

#include "Containers/ArrayView.h"
#include "StateTreeIndexTypes.h"
#include "StateTreeTraceTypes.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Containers/Timelines.h"

namespace UE::StateTreeDebugger { struct FInstanceDescriptor; }
struct FStateTreeInstanceDebugId;
class UStateTree;

namespace UE::StateTreeDebugger
{
	/**
	 * A StateTree asset the trace references whose UStateTree was not loaded when its debug-id event was analyzed,
	 * so a game-thread caller can load it and resolve it through IEditableStateTreeTraceProvider.
	 */
	struct FUnresolvedAsset
	{
		FString ObjectPath;
		uint32 CompiledDataHash = 0;
		FStateTreeIndex16 AssetDebugId;
	};
}

class IStateTreeTraceProvider : public TraceServices::IProvider
{
public:
	typedef TraceServices::ITimeline<FStateTreeTraceEventVariantType> FEventsTimeline;

	/**
	 * Return instance descriptor associated to the given instance id.
	 * @param InstanceId Id of a specific instance to get the descriptor for.
	 * @return Shared pointer to the descriptor if the specified instance was found.
	 */
	virtual TSharedPtr<const UE::StateTreeDebugger::FInstanceDescriptor> GetInstanceDescriptor(const FStateTreeInstanceDebugId InstanceId) const = 0;

	/**
	 * Return all instances with events in the traces.
	 * @param OutInstances List of all instances with events in the traces regardless if they are active or not.
	 */
	virtual void GetInstances(TArray<const TSharedRef<const UE::StateTreeDebugger::FInstanceDescriptor>>& OutInstances) const = 0;

	UE_DEPRECATED(5.7, "Use the version with TSharedRef array instead")
	virtual void GetInstances(TArray<UE::StateTreeDebugger::FInstanceDescriptor>& OutInstances) const final
	{
	}

	/**
	 * Execute given function receiving an event timeline for a given instance or all timelines if instance not specified.  
	 * @param InstanceId Id of a specific instance to get the timeline for; could be an FStateTreeInstanceDebugId::Invalid to go through all timelines
	 * @param Callback Function called for timeline(s) matching the provided Id 
	 * @return True if the specified instance was found for a given Id or at least one timeline was found when no specific Id is provided. 
	 */
	virtual bool ReadTimelines(const FStateTreeInstanceDebugId InstanceId, TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const = 0;

	/**
	 * Execute given function receiving an event timeline for all timelines matching a given asset.  
	 * @param StateTree Asset that must be used by the instance to be processed
	 * @param Callback Function called for timeline(s) matching the provided asset 
	 * @return True if the specified instance was found for a given Id or at least one timeline was found when no specific Id is provided. 
	 */
	virtual bool ReadTimelines(const UStateTree& StateTree, TFunctionRef<void(const FStateTreeInstanceDebugId ProcessedInstanceId, const FEventsTimeline&)> Callback) const = 0;

	/**
	 * Fills the list of assets referenced by the trace whose UStateTree was not loaded during analysis.
	 * A game-thread caller loads these and passes their debug ids to IEditableStateTreeTraceProvider::ResolveAssets.
	 */
	virtual void GetUnresolvedAssets(TArray<UE::StateTreeDebugger::FUnresolvedAsset>& OutUnresolvedAssets) const {}

	/**
	 * Returns a counter incremented each time events held for unresolved assets are replayed into the timelines.
	 * Those events are older than what a consumer may already have read, so a change means the trace has to be read again.
	 */
	virtual uint32 GetResolveGeneration() const { return 0; }
};

/**
 * Mutations a game-thread caller can apply to the StateTree trace provider,
 * obtained through IAnalysisSession::EditProvider.
 */
class IEditableStateTreeTraceProvider : public TraceServices::IEditableProvider
{
public:
	/**
	 * Resolves the given unresolved assets against the objects now resident
	 * and replays the instance events buffered while they were missing.
	 * An asset still not found, or found with a different compiled data hash,
	 * is given up on and the events buffered for its instances are dropped,
	 * except for an instance held only for a linked asset, whose events replay without that asset's states.
	 * Every given asset leaves the unresolved list either way.
	 * Call on the game thread, under an edit scope on this provider,
	 * after loading the assets reported by IStateTreeTraceProvider::GetUnresolvedAssets.
	 * @return true if held events were replayed,
	 * which means instances and events older than a consumer's last read became readable.
	 */
	virtual bool ResolveAssets(TConstArrayView<FStateTreeIndex16> AssetDebugIds) = 0;
};

#endif // WITH_STATETREE_TRACE_DEBUGGER
