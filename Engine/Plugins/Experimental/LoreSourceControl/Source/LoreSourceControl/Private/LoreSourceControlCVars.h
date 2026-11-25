// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

namespace LoreSourceControlCVars
{

// Is the URCv2 binary compatibility check enabled?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlCompatibilityCheckV2;

// The interval for the async save timer.
extern TAutoConsoleVariable<int32> CVarLoreRevisionControlAsyncSaveIntervalV2;

// The interval for the async push timer.
extern TAutoConsoleVariable<int32> CVarLoreRevisionControlAsyncPushIntervalV2;

// Is the directory pruning enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlPruneDirectoriesEnable;

// Is the directory tracking enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlTrackDirectoriesEnable;

// Is committing on check-in when none of the files changed enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlForceCheckInEnable;

// Is scanning the whole repository for changes on disk in the initial status enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlInitialScanEnable;

// Is the support for parallel SCC operations enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlOptimizeParallelOperations;

// Is the support for SCC operations without disk reset enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlOptimizeNoReset;

// Is the support for in-place lock status updates enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlOptimizeLockStatus;

// Is the diagnostic logging of source control states written into TEDS enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlTedsLogStateUpdates;

// Is the consolidated branch explorer view enabled or not?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlBranchExplorerConsolidatedView;

// Does the branch list include every remote branch, or only local branches with remote state filled per branch?
extern TAutoConsoleVariable<bool> CVarLoreRevisionControlBranchExplorerRemoteBranchesEnabled;

}