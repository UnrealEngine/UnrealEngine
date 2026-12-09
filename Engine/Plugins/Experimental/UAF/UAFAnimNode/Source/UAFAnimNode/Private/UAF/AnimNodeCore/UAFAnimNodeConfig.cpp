// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAnimNodeConfig.h"

#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"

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

	// The cluster hysteresis, see FUAFAnimNodeClusterInstanceState.
	// The updates read AnimNodeClusterHysteresisSettings, which the CVars update when they change.
	FUAFAnimNodeClusterHysteresisSettings AnimNodeClusterHysteresisSettings;

	void UpdateAnimNodeClusterHysteresisSettings()
	{
		FUAFAnimNodeClusterHysteresisSettings Settings;
		Settings.EnableAtNodes = uint32(FMath::Max(AnimNodeClusterEnableAtNodes, 0));
		Settings.DisableBelowNodes = uint32(FMath::Clamp(AnimNodeClusterDisableBelowNodes, 0, int32(Settings.EnableAtNodes)));
		Settings.NumUpdates = uint32(FMath::Clamp(AnimNodeClusterHysteresisUpdates, 1, int32(TNumericLimits<uint16>::Max())));

		// A worker that updates a graph during the store can read a mix of the old and the new values for one update.
		// The hysteresis only counts updates, so that update is still correct.
		AnimNodeClusterHysteresisSettings = Settings;
	}

	static void OnAnimNodeClusterHysteresisChanged(IConsoleVariable* Variable)
	{
		UpdateAnimNodeClusterHysteresisSettings();
	}

	int32 AnimNodeClusterEnableAtNodes = 0;
	static FAutoConsoleVariableRef CVar_AnimNodeClusterEnableAtNodes(TEXT("UAF.AnimNodeClusters.EnableAtNodes"), AnimNodeClusterEnableAtNodes,
		TEXT("Cluster hysteresis: a graph instance without clusters creates them after UAF.AnimNodeClusters.HysteresisUpdates updates in a row that visit at least this many nodes. ")
		TEXT("A new instance starts without clusters. 0 (default) turns the hysteresis off: every instance uses clusters while UAF.EnableAnimNodeClusters is on."),
		FConsoleVariableDelegate::CreateStatic(&OnAnimNodeClusterHysteresisChanged));

	int32 AnimNodeClusterDisableBelowNodes = 0;
	static FAutoConsoleVariableRef CVar_AnimNodeClusterDisableBelowNodes(TEXT("UAF.AnimNodeClusters.DisableBelowNodes"), AnimNodeClusterDisableBelowNodes,
		TEXT("Cluster hysteresis: a graph instance with clusters releases them after UAF.AnimNodeClusters.HysteresisUpdates updates in a row that visit fewer nodes than this. ")
		TEXT("Clamped to UAF.AnimNodeClusters.EnableAtNodes. Between the two values an instance keeps its state. Default 0 (never release)."),
		FConsoleVariableDelegate::CreateStatic(&OnAnimNodeClusterHysteresisChanged));

	int32 AnimNodeClusterHysteresisUpdates = 30;
	static FAutoConsoleVariableRef CVar_AnimNodeClusterHysteresisUpdates(TEXT("UAF.AnimNodeClusters.HysteresisUpdates"), AnimNodeClusterHysteresisUpdates,
		TEXT("Cluster hysteresis: the number of updates in a row past UAF.AnimNodeClusters.EnableAtNodes or below UAF.AnimNodeClusters.DisableBelowNodes before a graph instance ")
		TEXT("creates or releases its clusters (1 to 65535). Default 30."),
		FConsoleVariableDelegate::CreateStatic(&OnAnimNodeClusterHysteresisChanged));

	// A CVar that registers after an ini file or the command line set it takes that value before its callback is bound.
	// This happens when the module loads after the device profile CVars apply (modular builds) and on a hot reload.
	// This object comes after the three CVars in this file, so it clamps their values once they are registered.
	static struct FAnimNodeClusterHysteresisSettingsInit
	{
		FAnimNodeClusterHysteresisSettingsInit()
		{
			UpdateAnimNodeClusterHysteresisSettings();
		}
	} AnimNodeClusterHysteresisSettingsInit;
}
#endif

#if UE_UAF_ENABLE_ANIM_NODE_CLUSTER_LOGGING
DEFINE_LOG_CATEGORY(LogUAFAnimNodeCluster);
#endif
