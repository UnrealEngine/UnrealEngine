// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "DumpNaniteFingerprintCommandlet.generated.h"

/**
 * Builds the Nanite data for one or more Nanite-enabled assets and writes a
 * deterministic text fingerprint per asset for offline A/B comparison of Nanite
 * builder changes. Supports UNaniteDisplacedMesh, UStaticMesh, and world packages
 * containing ALandscapeProxy actors with bEnableNanite=true (expanded to per-Nanite-
 * component UStaticMesh fingerprints, one output file per component).
 *
 * The fingerprint covers FResources buffer CRCs, layout counts, bounds, and
 * per-page CRCs, so `diff -u before.txt after.txt` localizes which page (or
 * top-level buffer) diverged.
 *
 * Usage:
 *   UnrealEditor-Cmd.exe <Game> -run=DumpNaniteFingerprint
 *       -Package=/Game/Path/To/Mesh
 *       -OutFile=W:/scratch/fingerprint.txt
 *
 *   UnrealEditor-Cmd.exe <Game> -run=DumpNaniteFingerprint
 *       -PackageList=W:/scratch/assets.txt
 *       -OutDir=W:/scratch/fingerprints
 *
 *   UnrealEditor-Cmd.exe <Game> -run=DumpNaniteFingerprint
 *       -Package=/Game/Path/To/Mesh
 *       -OutDir=W:/scratch/iter
 *       -Iterations=20
 *
 *   UnrealEditor-Cmd.exe <Game> -run=DumpNaniteFingerprint
 *       -EnumerateNaniteAssets
 *       -OutFile=W:/scratch/nanite_assets.txt
 *       [-PathFilter=/Game/Athena] [-CollectionFilter=Audit_InCook]
 *       [-SkipStaticMesh] [-SkipDisplacedMesh] [-IncludeLandscapes]
 *       [-SampleSize=50] [-RescanAllContent]
 *
 * -EnumerateNaniteAssets scans the asset registry and writes a -PackageList-compatible
 * text file. By default it includes Nanite-enabled UStaticMesh (tag-based filter, fast)
 * and all UNaniteDisplacedMesh assets (no tag needed). -PathFilter restricts the AR
 * scan to a subtree; -CollectionFilter narrows the scan to a named collection (e.g.
 * "Audit_InCook" or collection-path syntax "Local:Foo/Bar"); -SkipStaticMesh /
 * -SkipDisplacedMesh exclude one type. PathFilter and CollectionFilter AND together.
 *
 * -RescanAllContent forces ScanPathsSynchronous on /Game before any per-type query.
 * Use this when AR scan coverage is incomplete (external-actor packaging, plugin
 * content not in default scan paths, custom exclusions in DefaultEngine.ini). Slow
 * on first run for big projects; cached on subsequent runs. Without it, the commandlet
 * still auto-rescans the conventional /Game/NaniteDisplacement path if its primary
 * displaced-mesh query returns zero, but other content gaps may go undetected.
 *
 * -IncludeLandscapes additionally scans UWorld assets for ALandscapeProxy actors with
 * bEnableNanite=true. This requires loading every matching UWorld (no tag-based
 * shortcut exists since landscapes are inner-objected actors, not standalone assets),
 * which is significantly slower than the tag-based static-mesh path. Streaming
 * sublevels that don't load with the persistent level are not inspected — landscapes
 * living only in unloaded streaming sublevels are missed. Each detected world is
 * emitted to the package list once; ResolveAssets expands it into per-Nanite-component
 * static mesh fingerprints at consumption time.
 *
 * -SampleSize=N applies N per asset type independently, so up to 2N total (3N with
 * -IncludeLandscapes, which samples landscape worlds as a third type):
 *   - UStaticMesh assets are bucketed into 5 log-scale triangle-count buckets
 *     (<1k, 1k-10k, 10k-100k, 100k-1M, 1M+) with N/5 slots per bucket. The actual
 *     selection within each bucket uses a deterministic hash-based pseudo-shuffle
 *     so the picks are stable across runs but unbiased by directory layout.
 *   - UNaniteDisplacedMesh assets shuffle uniformly (no useful tag to stratify on).
 *   - Landscape worlds (only with -IncludeLandscapes) use the same deterministic
 *     package-path-hash pseudo-shuffle as UNaniteDisplacedMesh (not the first N encountered).
 * The output header reports the per-bucket distribution so the slice's shape is
 * visible without inspecting individual assets.
 *
 * With -Iterations=N (N > 1), the build is run N times in one process. The
 * fingerprint text from each iteration is CRC-hashed for identity, and the
 * commandlet writes one file per *distinct* fingerprint (named
 * <asset>.fp<hash>.txt) plus a <asset>.summary.txt distribution. The process
 * exits non-zero if any iteration diverged. Use this to catch latent
 * non-determinism (parallel-hash chain order, thread-scheduling-sensitive
 * reductions).
 *
 * To make iteration mode actually re-run the builder each iteration (rather than
 * serving cached bytes from the DDC), a per-iteration salt is mixed into the DDC
 * key construction for both asset types so each iteration is a natural cache
 * miss. The salt-keyed entries pollute the local DDC; recommended to run with
 * -DDC=Cold to avoid that — the commandlet warns if -DDC=Cold is not present
 * when Iterations > 1.
 *
 * -OnlyWriteOnDivergence suppresses per-fingerprint and summary file output for
 * deterministic assets (one unique fingerprint, no failures). Useful for batch
 * runs over large content slices — only assets that need investigation produce
 * files. Per-iteration progress is still logged.
 *
 * -Platform=<Name> accepts any registered target platform (e.g. Windows,
 * WindowsClient, Linux, Mac, Android). Defaults to the running platform when
 * omitted. Cross-platform fingerprinting is useful for confirming that a builder
 * change behaves the same way for each cook target — divergence between the
 * running platform and, say, WindowsClient on the same CL points to platform-
 * specific code paths (float ordering, library version differences, etc.).
 *
 * For a single build (-Iterations<=1, the default) the commandlet does not bypass the
 * DDC on its own — the public ICache API has no record-delete entry — so a cache hit
 * serves previously cached bytes rather than the current builder output. To force the
 * builder to run in that case, invoke with -DDC-Verify=NaniteDisplacedMesh (displaced
 * meshes), -DDC-Verify=StaticMesh (static meshes), or bare -DDC-Verify (everything);
 * the commandlet warns at startup if none are set. Iteration mode (-Iterations>1) does
 * not need -DDC-Verify — the per-iteration salt above already makes every iteration a
 * natural cache miss.
 */
UCLASS()
class UDumpNaniteFingerprintCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UDumpNaniteFingerprintCommandlet(const FObjectInitializer& Init);

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& FullCommandLine) override;
	//~ End UCommandlet Interface
};
