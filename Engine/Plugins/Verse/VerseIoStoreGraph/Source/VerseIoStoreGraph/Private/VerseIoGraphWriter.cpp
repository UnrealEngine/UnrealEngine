// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseIoGraphWriter.h"

#if WITH_EDITOR

#include "Cooker/CookArtifact.h"
#include "CoreGlobals.h"
#include "ISolarisRuntime.h"
#include "SolarisLoadCompilerModule.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "UObject/ICookInfo.h"
#include "UObject/NameTypes.h"
#include "ULangUEUtils.h"
#include "VerseDefinitionPackageId.h"
#include "VerseIoGraph.h"
#include "VerseVM/VVMNames.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseIoGraph, Log, All);

namespace UE::Verse::IoStore
{

namespace
{

const FName SolarisLoadCompilerModuleName(TEXT("SolarisLoadCompiler"));

/** FGraph::AddDefinition for the compiler's (Verse package, scope path) pair. */
FPackageId RegisterDefinition(
	FGraph& Manifest,
	FName VersePackageName,
	const uLang::CUTF8String& DecoratedName)
{
	const FString DecoratedNameString = FULangConversionUtils::ULangStrToFString(DecoratedName);

	TStringBuilder<256> PackageNameString;
	PackageNameString << VersePackageName;

	// Both parts are locals that outlive Path, which is required: FReferenceId holds views.
	const FReferenceId Path(PackageNameString.ToView(), DecoratedNameString);

	FPackageId Id;
	FString Error;
	if (!Manifest.AddDefinition(Path, Id, Error))
	{
		UE_LOGF(LogVerseIoGraph, Fatal, "%ls", *Error);
	}
	return Id;
}

/**
 * Builds the graph for the plugin being cooked.
 *
 * Returns false, having logged an error, if the compiler's data cannot vouch for a complete graph - in which case no
 * graph must be stored, because an incomplete one is indistinguishable from a correct one downstream.
 */
bool BuildGraphForPlugin(const FString& DLCPluginName, FGraph& OutManifest, int32& OutNumEdges)
{
	using namespace ::Verse::Names;
	using namespace UE::VersePackage;

	ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();

	const FName PluginPackages[] = {
		GetVersePackageNameForContent(FName(DLCPluginName)),
		FName(GetVersePackageNameForAssets(FStringView(DLCPluginName)).ToView()),
	};

	FGraph Manifest;

	// What became of each package, so that an empty graph can be diagnosed from a shipped cook log.
	TStringBuilder<256> PackageOutcomes;
	auto RecordOutcome = [&PackageOutcomes](FName VersePackageName, const TCHAR* Outcome)
	{
		PackageOutcomes << (PackageOutcomes.Len() > 0 ? TEXT("; ") : TEXT("")) << TEXT('\'') << VersePackageName << TEXT("' ") << Outcome;
	};

	for (const FName VersePackageName : PluginPackages)
	{
		TArray<FAssetUsageNodeRecord> AssetUsageNodes;
		if (!CompilerModule.GetAssetUsageNodes(VersePackageName, AssetUsageNodes))
		{
			// Not compiled or loaded: a plugin with no Verse source has no Content package, and one without asset
			// reflection no Assets package.
			RecordOutcome(VersePackageName, TEXT("not registered"));
			continue;
		}
		if (AssetUsageNodes.IsEmpty())
		{
			// The caller has established that the asset-usage pass ran, so this is a package with no pathable
			// definitions (only using-declarations, say), not missing data.
			RecordOutcome(VersePackageName, TEXT("has an empty asset graph"));
			continue;
		}

		checkf(CompilerModule.GetWorkingRuntime()->IsCompiled(VersePackageName) == ::Verse::EVersePackageCompiled::Compiled,
			TEXT("Verse package '%s' of the plugin being cooked was not compiled from source."),
			*VersePackageName.ToString());

		RecordOutcome(VersePackageName, TEXT("has asset-graph definitions"));
		UE_LOGF(LogVerseIoGraph, Verbose, "Verse package '%ls': asset graph has %d definition(s)",
			*VersePackageName.ToString(), AssetUsageNodes.Num());

		TSet<FName> AssetPackageNames;
		for (const FAssetUsageNodeRecord& Node : AssetUsageNodes)
		{
			const uLang::CUTF8String& DecoratedName = Node.Path;

			AssetPackageNames.Reset();
			for (const FSoftObjectPath& SoftObjectPath : Node.SoftObjectPaths)
			{
				const FName AssetPackageName = SoftObjectPath.GetLongPackageFName();
				if (!AssetPackageName.IsNone())
				{
					AssetPackageNames.Add(AssetPackageName);
				}
			}

			const FPackageId NodeId = RegisterDefinition(Manifest, VersePackageName, DecoratedName);

			FGraphNode& Definition = Manifest.Nodes.AddDefaulted_GetRef();
			Definition.Id = NodeId;
			Definition.AssetPackages = AssetPackageNames.Array();
			Definition.DefinitionIds.Reserve(Node.Calls.Num() + Node.Imports.Num());
			for (const uLang::CUTF8String& Call : Node.Calls)
			{
				Definition.DefinitionIds.AddUnique(RegisterDefinition(Manifest, VersePackageName, Call));
			}

			// Imports are edges too, and they are the only edges that ever cross a plugin boundary.
			//
			// The asset-usage graph splits a definition's outgoing references by package: Calls stay inside it,
			// Imports name a definition in another one. The token graph needs both, and needs them
			// indistinguishable: a node's DefinitionIds are token FPackageIds minted by RegisterDefinition from a
			// (Verse package, scope path) pair, and that is exactly the shape of an Import. Minting a cross-plugin
			// edge this way is what makes the two cooks meet - Depends' edge token byte-equals the node token
			// Depended minted for the same definition, which is the join the container build and the runtime walk.
			// Feeding only Calls here leaves every manifest internally consistent and mutually disconnected, so
			// on-demand install fetches a plugin's own assets and silently never fetches what its Verse reaches
			// next door.
			for (const TPair<FName, uLang::CUTF8String>& Import : Node.Imports)
			{
				Definition.DefinitionIds.AddUnique(RegisterDefinition(Manifest, Import.Key, Import.Value));
			}

			UE_LOGF(LogVerseIoGraph, Verbose,
				"  %ls '%s': class=%s assets=%d edges=%d (imports=%d)",
				*VersePackageName.ToString(), DecoratedName.AsCString(), Node.ParentClass.AsCString(),
				Definition.AssetPackages.Num(), Definition.DefinitionIds.Num(),
				Node.Imports.Num());
		}
	}

	// No sorting here: FGraph::Save writes in a canonical order whatever order the compiler handed things over in.
	OutNumEdges = 0;
	for (const FGraphNode& Node : Manifest.Nodes)
	{
		OutNumEdges += Node.AssetPackages.Num() + Node.DefinitionIds.Num();
	}

	if (Manifest.IsEmpty())
	{
		// Still store it. An absent graph and an empty one mean different things to the container build, and only the
		// empty one says "this cook ran and found nothing" rather than "nobody told me".
		//
		// The outcomes say why, so an empty graph can be diagnosed from a shipped cook log instead of a debugger:
		// "not registered" means the plugin has no such package (or its name disagrees with the plugin's), whereas an
		// empty asset graph with the pass enabled means the compiler recorded no per-definition dependencies and the
		// fault is upstream in FAssetUsageVisitor.
		UE_LOGF(LogVerseIoGraph, Display,
			"No Verse reference graph edges for plugin '%ls' (%ls); storing an empty graph.",
			*DLCPluginName, *PackageOutcomes);
	}

	OutManifest = MoveTemp(Manifest);
	return true;
}

} // namespace

/**
 * Contributes the graph to the cook's oplog at the end of the cook. For a Zen cook that stores it in Zen server with
 * the cooked packages, which is where the container build reads cook output from.
 */
class FGraphCookArtifact final : public UE::Cook::ICookArtifact
{
public:
	struct FPending
	{
		/** The DLC whose Verse build produced the graph, checked against the DLC actually being cooked. */
		FString DLCName;
		FGraph Graph;
		/** Only for the log line; the graph itself stores edges per node. */
		int32 NumEdges = 0;
	};

	/**
	 * The graph from the last Verse build of the DLC being cooked, or unset if that build could not produce a complete
	 * one (FGraphWriter::OnBuildComplete has logged why).
	 *
	 * Overwritten rather than accumulated: the prewarmed content-worker engine builds Verse once for its
	 * __PREWARM_PLACEHOLDER__ before the real cook command arrives, so the last build to complete is the one that
	 * describes what is actually cooked. Kept after it is stored, because StoreDataInOplog runs once per platform.
	 */
	TOptional<FPending> Pending;

	/** The cook session this artifact is registered with. Set by FGraphWriter::OnConfigureCookSession. */
	UE::Cook::ICookInfo* CookInfo = nullptr;

	virtual FString GetArtifactName() const override
	{
		return TEXT("VerseReferenceGraph");
	}

	virtual void StoreDataInOplog(UE::Cook::Artifact::FStoreDataInOplogContext& Context) override
	{
		if (CookInfo == nullptr)
		{
			return;
		}

		const FString DLCName = CookInfo->GetDLCName();

		// IPackageWriter::AppendOp is a no-op unless the writer stores an oplog (Zen). A loose cook would drop the graph
		// without a word, and the container build would then see no Verse edges for this plugin at all. Without an
		// oplog there is no earlier graph to hide either, so a cook with nothing to store has nothing to report.
		if (!CookInfo->GetCookCapabilities(Context.TargetPlatform).bOplogAttachments)
		{
			if (Pending.IsSet())
			{
				UE_LOGF(LogVerseIoGraph, Error,
					"The cook for plugin '%ls' does not write an oplog (it is not a Zen cook), so its Verse reference "
					"graph cannot be stored and the container build would see no Verse edges for it.",
					*DLCName);
			}
			return;
		}

		const FName Key = FGraph::GetOplogKey(DLCName);

		// Every other path stores something under Key: an incremental cook keeps the previous cook's ops, so storing
		// nothing would leave its graph looking as though it described this cook.
		FCbWriter Writer;
		if (!Pending.IsSet())
		{
			UE_LOGF(LogVerseIoGraph, Display,
				"No Verse reference graph was built for plugin '%ls'; storing a tombstone in the oplog as '%ls'.",
				*DLCName, *Key.ToString());
			FGraph::SaveAbsent(Writer, TEXT("the cook built no graph; see its log for why"));
			Context.AppendOp(Key, Writer.Save().AsObject());
			return;
		}

		if (!Pending->DLCName.Equals(DLCName, ESearchCase::IgnoreCase))
		{
			UE_LOGF(LogVerseIoGraph, Error,
				"The Verse reference graph was built for plugin '%ls' but the cook is for plugin '%ls'; storing a "
				"tombstone in the oplog rather than the wrong plugin's graph.",
				*Pending->DLCName, *DLCName);
			FGraph::SaveAbsent(Writer, TEXT("the cook built a graph for a different plugin"));
			Context.AppendOp(Key, Writer.Save().AsObject());
			return;
		}

		Pending->Graph.Save(Writer);
		Context.AppendOp(Key, Writer.Save().AsObject());

		UE_LOGF(LogVerseIoGraph, Display,
			"Stored Verse reference graph for plugin '%ls' in the oplog as '%ls' (%d node(s), %d edge(s), %d named ID(s)).",
			*DLCName, *Key.ToString(), Pending->Graph.Nodes.Num(), Pending->NumEdges, Pending->Graph.DebugPaths.Num());
	}
};

FGraphWriter::FGraphWriter()
	: Artifact(MakeRefCount<FGraphCookArtifact>())
{
	OnConfigureCookSessionHandle =
		UE::Cook::FDelegates::ConfigureCookSession.AddRaw(this, &FGraphWriter::OnConfigureCookSession);

	if (ISolarisLoadCompilerModule::IsLoaded())
	{
		BindToCompiler();
		return;
	}

	// This module loads at PostConfigInit, before SolarisLoadCompiler (PreLoadingScreen), so the compiler usually is
	// not there yet. Binding the moment it loads, rather than at some later engine-init delegate, guarantees no Verse
	// build can complete unobserved.
	OnModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(this, &FGraphWriter::OnModulesChanged);
}

FGraphWriter::~FGraphWriter()
{
	if (OnModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(OnModulesChangedHandle);
	}

	if (OnBuildCompleteHandle.IsValid() && ISolarisLoadCompilerModule::IsLoaded())
	{
		ISolarisLoadCompilerModule::Get().OnBuildComplete().Remove(OnBuildCompleteHandle);
	}

	if (OnConfigureCookSessionHandle.IsValid())
	{
		UE::Cook::FDelegates::ConfigureCookSession.Remove(OnConfigureCookSessionHandle);
	}

	// The cooker may still hold a reference to the artifact; make sure it no longer points at a session through us.
	Artifact->CookInfo = nullptr;
}

/**
 * The point in the pipeline where the un-flattened per-definition graph exists. Building it here and storing it at
 * the end of the cook is not a convenience - see the class comment for why the two cannot be the same moment.
 */
void FGraphWriter::BindToCompiler()
{
	OnBuildCompleteHandle = ISolarisLoadCompilerModule::Get().OnBuildComplete().AddRaw(this, &FGraphWriter::OnBuildComplete);
}

void FGraphWriter::OnModulesChanged(FName ModuleName, EModuleChangeReason Reason)
{
	if (Reason == EModuleChangeReason::ModuleLoaded && ModuleName == SolarisLoadCompilerModuleName)
	{
		FModuleManager::Get().OnModulesChanged().Remove(OnModulesChangedHandle);
		OnModulesChangedHandle.Reset();
		BindToCompiler();
	}
}

void FGraphWriter::OnBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults)
{
	if (!BuildResults->bSuccess)
	{
		return;
	}

	// Same gate as the DLC asset-preloading branch in FSolarisEditorModule::OnScriptBuildComplete: this only makes
	// sense during the commandlet-driven cook of a specific plugin.  The cook session is not configured yet at this
	// point, so the command line is the only place to learn which plugin that is.
	FString DLCPluginName;
	if (!FParse::Value(FCommandLine::Get(), TEXT("DLCNAME="), DLCPluginName) || !IsRunningCommandlet())
	{
		return;
	}

	// Whatever an earlier build staged no longer describes what is being cooked. If this build cannot produce a
	// complete graph, none must be stored: the tombstone StoreDataInOplog writes instead says "nobody told me", while
	// a stale or partial graph silently claims edges are complete.
	Artifact->Pending.Reset();

	if (!BuildResults->bAssetUsageGraphed)
	{
		UE_LOGF(LogVerseIoGraph, Log,
			"The Verse build did not graph asset usage, not writing an IO graph for plugin '%ls'.", *DLCPluginName);
		return;
	}

	FGraphCookArtifact::FPending NewPending;
	NewPending.DLCName = DLCPluginName;
	if (BuildGraphForPlugin(DLCPluginName, NewPending.Graph, NewPending.NumEdges))
	{
		Artifact->Pending.Emplace(MoveTemp(NewPending));
	}
}

void FGraphWriter::OnConfigureCookSession(UE::Cook::ICookInfo& CookInfo)
{
	using namespace UE::Cook;

	// Only a by-the-book DLC cook produces a plugin's containers, which is what the graph is for. Registering the same
	// artifact again in a later session is a no-op on the cooker's side, so no unregistration is needed in between.
	if (CookInfo.GetCookType() != ECookType::ByTheBook || CookInfo.GetCookingDLC() != ECookingDLC::Yes)
	{
		return;
	}

	Artifact->CookInfo = &CookInfo;
	CookInfo.RegisterArtifact(Artifact.GetReference());
}

} // namespace UE::Verse::IoStore

#endif // WITH_EDITOR
