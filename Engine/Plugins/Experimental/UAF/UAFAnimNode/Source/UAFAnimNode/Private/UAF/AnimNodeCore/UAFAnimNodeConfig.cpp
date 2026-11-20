// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeConfig.h"

#include "HAL/IConsoleManager.h"

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
namespace UE::UAF
{
	// Read on each graph update. A change during play is safe: the rig unit releases the clusters when this turns off
	bool bEnableAnimNodeClusters = true;
	static FAutoConsoleVariableRef CVar_EnableAnimNodeClusters(TEXT("UAF.EnableAnimNodeClusters"), bEnableAnimNodeClusters, TEXT("Whether or not to enable AnimNode clusters"));

	// A node without PreUpdate and PostUpdate allocates nothing, so it does not need a stack frame of its own
	bool bSkipIdleAnimNodeClusterFrames = true;
	static FAutoConsoleVariableRef CVar_SkipIdleAnimNodeClusterFrames(TEXT("UAF.AnimNodeClusters.SkipIdleFrames"), bSkipIdleAnimNodeClusterFrames,
		TEXT("Whether a clustered node that implements neither PreUpdate nor PostUpdate skips its stack frame (default true)."));

	// Read on each graph update. Used to measure the prefetch.
	bool bPrefetchAnimNodeClusterMembers = true;
	static FAutoConsoleVariableRef CVar_PrefetchAnimNodeClusterMembers(TEXT("UAF.AnimNodeClusters.Prefetch"), bPrefetchAnimNodeClusterMembers,
		TEXT("Whether the traversal prefetches the members and the external children of a cluster when it starts to visit the cluster (default true)."));
}
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTER_LOGGING
DEFINE_LOG_CATEGORY(LogUAFAnimNodeCluster);
#endif
