// Copyright Epic Games, Inc. All Rights Reserved.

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
