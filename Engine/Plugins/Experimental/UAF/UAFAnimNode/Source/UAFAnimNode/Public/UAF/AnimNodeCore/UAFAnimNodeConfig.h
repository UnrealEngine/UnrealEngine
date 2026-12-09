// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API UAFANIMNODE_API

// When enabled, anim nodes will be aggregated into clusters to improve performance
// Clusters allows the runtime to cache various things and prefetch ahead
#define UE_UAF_ENABLE_ANIM_NODE_CLUSTERS 0

// When enabled, anim node clusters will output verbose logging
#define UE_UAF_ENABLE_ANIM_NODE_CLUSTER_LOGGING 0

// When enabled, anim node interface queries can be cached
#define UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING 0

// When enabled, we track more data when caching interface queries to detect false positives
#define UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING_DEBUG 0

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
namespace UE::UAF
{
	// UAF.EnableAnimNodeClusters
	UE_API extern bool bEnableAnimNodeClusters;

	// UAF.AnimNodeClusters.SkipIdleFrames
	UE_API extern bool bSkipIdleAnimNodeClusterFrames;

	// UAF.AnimNodeClusters.Prefetch
	UE_API extern bool bPrefetchAnimNodeClusterMembers;

	/**
	 * UAF.AnimNodeClusters.EnableAtNodes, UAF.AnimNodeClusters.DisableBelowNodes and UAF.AnimNodeClusters.HysteresisUpdates.
	 * They set the cluster hysteresis of each graph instance, see FUAFAnimNodeClusterInstanceState.
	 */
	UE_API extern int32 AnimNodeClusterEnableAtNodes;
	UE_API extern int32 AnimNodeClusterDisableBelowNodes;
	UE_API extern int32 AnimNodeClusterHysteresisUpdates;

	/**
	 * The hysteresis CVars as the updates read them.
	 * They are clamped once when a CVar changes, not on each update.
	 */
	struct FUAFAnimNodeClusterHysteresisSettings
	{
		/**
		 * UAF.AnimNodeClusters.EnableAtNodes.
		 * 0 turns the hysteresis off.
		 */
		uint32 EnableAtNodes = 0;

		/** UAF.AnimNodeClusters.DisableBelowNodes, at most EnableAtNodes. */
		uint32 DisableBelowNodes = 0;

		/** UAF.AnimNodeClusters.HysteresisUpdates, 1 to 65535. */
		uint32 NumUpdates = 30;
	};

	UE_API extern FUAFAnimNodeClusterHysteresisSettings AnimNodeClusterHysteresisSettings;

	/**
	 * Clamps the three hysteresis CVars into AnimNodeClusterHysteresisSettings.
	 * The CVars call it when they change.
	 * Code that writes the variables of the CVars directly, for example a test, calls it afterward.
	 */
	UE_API void UpdateAnimNodeClusterHysteresisSettings();

	/**
	 * The cluster state of one graph instance.
	 * Its host keeps it across the updates and passes it to UpdateGraphOfInstance.
	 * With UAF.AnimNodeClusters.EnableAtNodes above 0, an instance uses clusters only when its updates visit enough nodes:
	 * - without clusters, it creates them after HysteresisUpdates updates in a row that visit EnableAtNodes nodes or more;
	 * - with clusters, it releases them after HysteresisUpdates updates in a row that visit fewer than DisableBelowNodes;
	 * - between the two values, it keeps its state.
	 * A new instance starts without clusters.
	 * UAF.EnableAnimNodeClusters 0 turns the clusters off for every instance.
	 * With EnableAtNodes 0 (the default), every instance uses clusters while UAF.EnableAnimNodeClusters is on.
	 * The struct is in this header, so that a host can hold it without UAFAnimNodeUpdate.h.
	 */
	struct FUAFAnimNodeClusterInstanceState
	{
		/** Whether the instance has clusters: its last update used UpdateGraphWithClusters. */
		bool bUsingClusters = false;

		/** The state of the hysteresis: whether the instance should use clusters. */
		bool bWantClusters = false;

		/** The updates in a row whose node count passed the threshold of the other state of the hysteresis. */
		uint16 NumUpdatesPastThreshold = 0;
	};
}
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTER_LOGGING
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogUAFAnimNodeCluster, Display, All);

#define UE_UAF_ANIM_NODE_CLUSTER_LOGF(Verbosity, Format, ...) \
	UE_LOGF(LogUAFAnimNodeCluster, Verbosity, (Format), ##__VA_ARGS__)

#define UE_UAF_ANIM_NODE_CLUSTER_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_UAF_ANIM_NODE_CLUSTER_LOG has been deprecated, please use UE_UAF_ANIM_NODE_CLUSTER_LOGF instead.") \
	UE_LOG(LogUAFAnimNodeCluster, Verbosity, (Format), ##__VA_ARGS__)
#else
#define UE_UAF_ANIM_NODE_CLUSTER_LOGF(Verbosity, Format, ...)
#define UE_UAF_ANIM_NODE_CLUSTER_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "UE_UAF_ANIM_NODE_CLUSTER_LOG has been deprecated, please use UE_UAF_ANIM_NODE_CLUSTER_LOGF instead.")
#endif

#undef UE_API
