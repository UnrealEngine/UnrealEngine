// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ASDPSDBManifest.h"
#include "ASDUtils.h"   // ASDCore::FApplicationDesc
#include "ASDCompileJobList.h"
#include "CompileDiscovery.h"
#include "CompileProfile.h"
#include "ASDPublishPlan.h"

namespace ASDTool
{

/** Discovery and publication options for a single SODB, or one SODB per library (bPerLibrary). */
struct FBuildCompileJobListParams
{
	FString SODBPath;             // SODB file or directory containing exactly one .sodb, or any number with bPerLibrary (required)
	FString OutputDir;            // Root for per-job OutputPath (required)
	FString PluginDir;            // Compiler plugin store (holds ASDCompilerPlugins.json); ignored when PreviewPluginDirs is set

	// Preview plugin folders, each holding the vendor's D3D12StateObjectCompilerPlugin.json; compiled instead of the store.
	TArray<FString> PreviewPluginDirs;

	// Caller context. Stored SODB/baseline identity is authoritative; only the local ExePath is retained.
	ASDCore::FApplicationDesc AppDesc;

	FString AdapterFamily;        // Single-family override (bypasses the profile); empty = all
	uint64  ABI = 0;              // ABI to pair with AdapterFamily (0 = all reported)

	FString CompileProfileFile;   // Optional compile-profile JSON path
	FString ProfileName;          // Profile to select within the file
	FString ExistingManifestPath; // Optional published baseline manifest for incremental planning; not with bPerLibrary
	// Each SODB is a library planned against its own baseline, written in its publish dir (ShaderIndex::GetLibraryPublishDir)
	// with its own publish plan and manifest. The jobs of every library share one job list.
	bool    bPerLibrary = false;
	FString ExistingManifestDir;  // bPerLibrary: baselines in the published layout (see ShaderIndex::GetLibraryPublishDir)
	bool    bLocalAdapter = false;// Restrict to installed-GPU families

	bool    bRequireSameSODB = false;   // A baseline with a different SODB is an error instead of a Replace
	bool    bAllowCoverageLoss = false; // Allow setup to omit baseline groups when planning Replace
	// Must match a same-SODB baseline's delivery; a new SODB (Replace) may switch.
	ASDCore::EPSDBDelivery Delivery = ASDCore::EPSDBDelivery::File;
	// False: a baseline published with a single delivery overrides Delivery, so incremental runs
	// keep the publishing build's delivery without being told it.
	bool    bDeliveryGiven = false;
	// bPerLibrary: OnDemandExport::ComputeOnDemandInputsId of each install-on-demand library, by library (SODB) name.
	// Goes into the library's CompileInputsId, so the baseline is current only for the same groups and export.
	TMap<FString, FIoHash> OnDemandInputsIds;
};

/** Discover and filter jobs, stamp compile identities, and plan publication.
 *  Persist OutPlan beside the job list for uploadpsdbs. Returns false with OutError on failure. */
bool BuildCompileJobList(
	const FBuildCompileJobListParams& Params,
	ASDCore::FASDCompileJobList& OutJobList,
	FASDPublishPlan& OutPlan,
	FString& OutError);

/** One library of a per-library run. */
struct FLibraryPublishPlan
{
	FString LibraryName;     // SODB base name
	FString OutputDir;       // Its publish dir (ShaderIndex::GetLibraryPublishDir) under OutputDir: job outputs, publish plan and manifest
	FASDPublishPlan Plan;
};

/** BuildCompileJobList for Params.bPerLibrary: plans every SODB on its own and returns the jobs of all
 *  libraries in one list. Every SODB must carry the same application identity. Without baselines every
 *  library is Initial; with bRequireSameSODB the baselines must be exactly this run's libraries. Every
 *  library must resolve the same delivery, which becomes OutJobList.Delivery. OutJobList.Libraries lists
 *  the planned libraries. OutPlans is sorted by library name. */
bool BuildPerLibraryCompileJobList(
	const FBuildCompileJobListParams& Params,
	ASDCore::FASDCompileJobList& OutJobList,
	TArray<FLibraryPublishPlan>& OutPlans,
	FString& OutError);

/** Use the same-SODB baseline identity, or read the original identity from the uncompressed SODB.
 *  The caller supplies only the machine-local ExePath. Missing SODB identity is fatal. */
bool ResolveCompileApplicationDesc(
	const FString& SODBPath,
	const FIoHash& SODBId,
	const ASDCore::FASDPSDBManifest* Baseline,
	const FString& ExePath,
	ASDCore::FApplicationDesc& OutDesc,
	FString& OutError);

bool ApplyCompileProfile(
	const FASDCompileProfile& Profile,
	const TArray<FCompilerPlugin>& Plugins,
	TArray<ASDCore::FASDCompileJobItem>& Jobs,
	FString& OutError);

/** Decide the publish action for Groups (every group this run could compile) against an optional
 *  baseline. OutPlan.Groups receives the groups that must be compiled; BaselineDigest is left for
 *  the caller. Update keeps baseline groups outside Groups; a baseline group is skipped when its
 *  CompileInputsId and output names match, or (Warning) when it was built by a newer compiler. */
bool DecidePublishPlan(
	const TArray<FASDPublishPlanGroup>& Groups,
	const ASDCore::FASDPSDBManifest* Baseline,
	const FIoHash& SODBId,
	bool bRequireSameSODB,
	bool bAllowCoverageLoss,
	FASDPublishPlan& OutPlan,
	FString& OutError);

/** Fails when Action keeps baseline payloads (Update, NoOp) and one of them has another kind than
 *  Delivery maps to (File -> "psdb", Bpt -> "bpt"), including mixed baselines. Replace keeps none, so
 *  it passes. */
bool ValidateBaselineDelivery(
	const ASDCore::FASDPSDBManifest& Baseline,
	ASDCore::EPSDBDelivery Delivery,
	EASDPublishAction Action,
	FString& OutError);

bool DeduplicateCompileJobs(
	TArray<ASDCore::FASDCompileJobItem>& Jobs,
	FString& OutError);

} // namespace ASDTool
