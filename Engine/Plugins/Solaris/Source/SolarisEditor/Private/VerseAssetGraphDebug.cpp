// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Text/UTF8String.h"

#if WITH_VERSE_COMPILER

DEFINE_LOG_CATEGORY_STATIC(LogVerseAssetGraphDebug, Log, All);

namespace
{
	void DumpVerseAssetGraph(const TArray<FString>& Args);
	void VerifyVerseAssetGraph(const TArray<FString>& Args);

	FAutoConsoleCommand GDumpVerseAssetGraphCommand(
		TEXT("Solaris.DumpVerseAssetGraph"),
		TEXT("Dump per-verse-definition asset dependencies. No args = every compiled package; <VersePackageName> = that package (forward); + <AssetPackageName> = also reverse (definitions referencing the asset)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&DumpVerseAssetGraph));

	FAutoConsoleCommand GVerifyVerseAssetGraphCommand(
		TEXT("Solaris.VerifyVerseAssetGraph"),
		TEXT("PoC check: walk the additive Verse dependency DAG to full depth and classify each definition vs the flattened AssetExports as MATCH / TIGHTER (DAG more precise, flatten over-reports) / DIVERGENT (DAG invented a dep). Success = 0 DIVERGENT (DAG is a subset of AssetExports)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&VerifyVerseAssetGraph));

	// Solaris.DumpVerseAssetGraph <VersePackageName> [<AssetPackageName>]
	// Forward dump for one package: each Verse definition (scope path) -> the asset packages it references.
	void DumpPackageForward(ISolarisRuntime& Runtime, const FName VersePackageName)
	{
		FVersePathAssetPathMap Exports;
		if (Runtime.GetAssetPackageExports(VersePackageName, Exports) && Exports.Num() > 0)
		{
			UE_LOG(LogVerseAssetGraphDebug, Display,
				TEXT("[DumpVerseAssetGraph] %s: %d verse definition(s):"), *VersePackageName.ToString(), Exports.Num());
			for (const TPair<uLang::CUTF8String, TSet<FName>>& Pair : Exports)
			{
				FString AssetsStr;
				for (const FName Asset : Pair.Value)
				{
					AssetsStr += (AssetsStr.IsEmpty() ? TEXT("") : TEXT(", "));
					AssetsStr += Asset.ToString();
				}
				UE_LOG(LogVerseAssetGraphDebug, Display, TEXT("    %s -> {%s}"),
					*FULangConversionUtils::ULangStrToFString(Pair.Key), *AssetsStr);

				// Also show this definition's DIRECT (single-hop) assets + definition edges,
				// to contrast with the flattened transitive set above.
				TSet<FName> DirectAssets;
				TArray<TPair<FName, uLang::CUTF8String>> Edges;
				if (Runtime.GetVersePathDirectDependencies(VersePackageName, Pair.Key, DirectAssets, Edges))
				{
					FString DirectStr;
					for (const FName Asset : DirectAssets)
					{
						DirectStr += (DirectStr.IsEmpty() ? TEXT("") : TEXT(", "));
						DirectStr += Asset.ToString();
					}
					FString EdgesStr;
					for (const TPair<FName, uLang::CUTF8String>& Edge : Edges)
					{
						EdgesStr += (EdgesStr.IsEmpty() ? TEXT("") : TEXT(", "));
						EdgesStr += FString::Printf(TEXT("%s:%s"), *Edge.Key.ToString(), *FULangConversionUtils::ULangStrToFString(Edge.Value));
					}
					UE_LOG(LogVerseAssetGraphDebug, Display, TEXT("        direct {%s} edges -> [%s]"), *DirectStr, *EdgesStr);
				}
			}
		}
		else
		{
			UE_LOG(LogVerseAssetGraphDebug, Display,
				TEXT("[DumpVerseAssetGraph] %s: no per-definition asset exports (package not compiled, or it references no assets)."),
				*VersePackageName.ToString());
		}
	}

	// Read-only diagnostic. Reflects in-memory compiler data; run after a Verse compile in the editor.
	//   (no args)                         -> dump FORWARD for every compiled package (discover the keys).
	//   <VersePackageName>                -> dump FORWARD for that package (AST package name, e.g. "VerseContent").
	//   <VersePackageName> <AssetPackage> -> also dump REVERSE: which verse definitions reference the asset.
	void DumpVerseAssetGraph(const TArray<FString>& Args)
	{
		ISolarisRuntime& Runtime = ISolarisModule::Get().GetRuntime().Get();

		if (Args.Num() < 1)
		{
			// Dump-all: enumerate every compiled package so the exact package + scope-path keys are visible.
			TArray<FName> PackageNames;
			Runtime.GetAllCompiledPackageNames(PackageNames);
			PackageNames.Sort(FNameLexicalLess());
			UE_LOG(LogVerseAssetGraphDebug, Display,
				TEXT("[DumpVerseAssetGraph] %d compiled package(s). Pass a package name to narrow, + an asset package for reverse refs."),
				PackageNames.Num());
			for (const FName PackageName : PackageNames)
			{
				DumpPackageForward(Runtime, PackageName);
			}
			return;
		}

		// FORWARD for the requested package.
		DumpPackageForward(Runtime, FName(*Args[0]));

		// REVERSE: verse definitions referencing the given asset package.
		if (Args.Num() >= 2)
		{
			const FName AssetPackageName(*Args[1]);
			TArray<TPair<FName, uLang::CUTF8String>> Referencers;
			if (Runtime.GetVersePathsReferencingAsset(AssetPackageName, /*MaxDepth*/ -1, Referencers))
			{
				UE_LOG(LogVerseAssetGraphDebug, Display,
					TEXT("[DumpVerseAssetGraph] %d verse definition(s) reference %s:"), Referencers.Num(), *AssetPackageName.ToString());
				for (const TPair<FName, uLang::CUTF8String>& Ref : Referencers)
				{
					UE_LOG(LogVerseAssetGraphDebug, Display, TEXT("    %s : %s"),
						*Ref.Key.ToString(), *FULangConversionUtils::ULangStrToFString(Ref.Value));
				}
			}
			else
			{
				UE_LOG(LogVerseAssetGraphDebug, Display,
					TEXT("[DumpVerseAssetGraph] no verse definitions reference %s."), *AssetPackageName.ToString());
			}
		}
	}

	// Solaris.VerifyVerseAssetGraph
	// Compares the additive DAG's full-depth closure against the flattened AssetExports for every compiled
	// definition and classifies the relationship:
	//   MATCH     -- graph closure == AssetExports (exact reproduction).
	//   TIGHTER   -- graph closure is a strict SUBSET of AssetExports (misses some, adds none). The DAG is MORE
	//                PRECISE here: AssetExports over-reports. (Seen with the compiler's member-attribution
	//                contamination -- e.g. a shared `material:ScalarParam` picks up an unrelated mesh asset from
	//                one referencer's `set GetMaterial[].ScalarParam` and bleeds it to every other referencer.
	//                The "flatten-only" assets are those spurious extras.)
	//   DIVERGENT -- graph closure contains an asset AssetExports does NOT (extra-in-graph > 0). The only
	//                genuinely bad case: the DAG invented a dependency. Expect zero.
	// Headline success = 0 DIVERGENT: the DAG is a subset of (== or tighter than) AssetExports everywhere, so it
	// never over- or mis-reports relative to the compiler's own data; where it differs, it is strictly tighter.
	void VerifyVerseAssetGraph(const TArray<FString>& Args)
	{
		ISolarisRuntime& Runtime = ISolarisModule::Get().GetRuntime().Get();

		TArray<FName> PackageNames;
		Runtime.GetAllCompiledPackageNames(PackageNames);
		PackageNames.Sort(FNameLexicalLess());

		int32 TotalDefs = 0, Match = 0, Tighter = 0, Divergent = 0, TighterNoNode = 0;
		for (const FName PackageName : PackageNames)
		{
			FVersePathAssetPathMap Exports;
			if (!Runtime.GetAssetPackageExports(PackageName, Exports))
			{
				continue;
			}
			for (const TPair<uLang::CUTF8String, TSet<FName>>& Pair : Exports)
			{
				++TotalDefs;

				// Full-depth graph walk. MAX_int32 (not <0) so we exercise the BFS, not the AssetExports shortcut.
				// bHasNode=false means the definition has no graph node at all (graph closure is empty) -- a
				// degenerate case of TIGHTER.
				TSet<FName> GraphClosure;
				const bool bHasNode = Runtime.GetVersePathAssetDependencies(PackageName, Pair.Key, MAX_int32, GraphClosure);

				const TSet<FName> FlattenOnly = Pair.Value.Difference(GraphClosure);  // in AssetExports, not in graph (over-report)
				const TSet<FName> GraphOnly = GraphClosure.Difference(Pair.Value);    // in graph, not in AssetExports (invented dep)

				if (GraphOnly.Num() > 0)
				{
					++Divergent;
					UE_LOG(LogVerseAssetGraphDebug, Warning,
						TEXT("[VerifyVerseAssetGraph] DIVERGENT %s : %s -- DAG INVENTED a dep: graph=%d AssetExports=%d (extra-in-graph=%d, flatten-only=%d)"),
						*PackageName.ToString(), *FULangConversionUtils::ULangStrToFString(Pair.Key),
						GraphClosure.Num(), Pair.Value.Num(), GraphOnly.Num(), FlattenOnly.Num());
					for (const FName Asset : GraphOnly)
					{
						UE_LOG(LogVerseAssetGraphDebug, Warning, TEXT("        extra-in-graph: %s"), *Asset.ToString());
					}
				}
				else if (FlattenOnly.Num() == 0)
				{
					++Match;
				}
				else
				{
					// Strict subset: the DAG is tighter, the flatten over-reports these assets.
					++Tighter;
					if (!bHasNode)
					{
						++TighterNoNode;
					}
					UE_LOG(LogVerseAssetGraphDebug, Display,
						TEXT("[VerifyVerseAssetGraph] TIGHTER %s : %s -- graph=%d AssetExports=%d; flatten over-reports %d asset(s)%s:"),
						*PackageName.ToString(), *FULangConversionUtils::ULangStrToFString(Pair.Key),
						GraphClosure.Num(), Pair.Value.Num(), FlattenOnly.Num(),
						bHasNode ? TEXT("") : TEXT(" [no graph node]"));
					for (const FName Asset : FlattenOnly)
					{
						UE_LOG(LogVerseAssetGraphDebug, Display, TEXT("        flatten-only: %s"), *Asset.ToString());
					}
				}
			}
		}

		UE_LOG(LogVerseAssetGraphDebug, Display,
			TEXT("[VerifyVerseAssetGraph] %d definition(s): %d MATCH, %d TIGHTER (DAG more precise; flatten over-reports; %d of these had no graph node), %d DIVERGENT (DAG invented a dep). DAG %s a subset of AssetExports."),
			TotalDefs, Match, Tighter, TighterNoNode, Divergent,
			(Divergent == 0) ? TEXT("IS") : TEXT("is NOT"));
	}
}

#endif // WITH_VERSE_COMPILER
