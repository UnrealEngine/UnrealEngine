// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeClusterConfig.h"

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTERS
namespace UE::UAF
{
	bool bEnableAnimNodeClusters = true;
	static FAutoConsoleVariableRef CVar_EnableAnimNodeClusters(TEXT("UAF.EnableAnimNodeClusters"), bEnableAnimNodeClusters, TEXT("Whether or not to enable AnimNode clusters"));
}
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTER_LOGGING
DEFINE_LOG_CATEGORY(LogUAFAnimNodeCluster);
#endif
