// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "DumpNaniteMeshStatsCommandlet.generated.h"

/**
 * Editor commandlet: builds the Nanite data for one or more assets and writes a per-mesh stats report
 * (CSV + JSON + a self-contained HTML dashboard) describing where a built Nanite mesh spends its bytes
 * and how its fallback was produced. Supports UStaticMesh, UNaniteDisplacedMesh, USkeletalMesh (each
 * Nanite or non-Nanite), and landscape world packages (expanded per Nanite component).
 *
 * Usage:
 *   UnrealEditor-Cmd <Game> -run=DumpNaniteMeshStats -Package=/Game/Path -OutDir=C:/Temp/stats
 *   UnrealEditor-Cmd <Game> -run=DumpNaniteMeshStats -PackageList=assets.txt -OutDir=... [-Platform=WindowsClient]
 * -PackageList: one package path per line ('#'/blank lines skipped); a DumpNaniteFingerprint enumerate
 * list is directly consumable. Writes nanite_mesh_stats.{csv,json,html} into -OutDir.
 *
 * Merge mode recombines existing reports without building any asset: -MergeInput=<csv> (repeatable)
 * and/or -MergeDir=<dir> (recursive). -ResolveNames additionally loads each displaced asset (no build)
 * to backfill base_mesh/displacement_maps. The merged JSON omits the per-LOD arrays (kept per source).
 *
 * The per-category byte breakdown only populates on a genuine build: a warm cache reports
 * stats_populated=false with zero byte columns, so pass -DDC=Cold to force a rebuild of every mesh.
 * The commandlet warns at startup if -DDC=Cold is not set.
 */
UCLASS()
class UDumpNaniteMeshStatsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UDumpNaniteMeshStatsCommandlet(const FObjectInitializer& Init);

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& FullCommandLine) override;
	//~ End UCommandlet Interface
};
