// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslDomain.h"

#include "BlueprintDslDocs.h"
#include "BlueprintDslDomainInternal.h"

#include "BlueprintDslLayout.h"
#include "BlueprintDslLower.h"
#include "BlueprintDslRaise.h"
#include "BlueprintDslShared.h"
#include "BlueprintDslSupport.h"
#include "Animation/AnimBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/World.h"
#include "BlueprintDslOps.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "GraphDsl/DslCommentRuns.h"
#include "GraphDsl/DslForm.h"
#include "GraphDsl/DslFormatter.h"
#include "GraphDsl/DslMetaKeywords.h"
#include "GraphDsl/DslNames.h"
#include "GraphDsl/DslParser.h"
#include "GraphDsl/DslRefs.h"
#include "GraphDsl/DslValueForms.h"
#include "GraphDsl/GraphDslLayeredLayout.h"

namespace UE::GraphDsl::BlueprintDsl
{
	FBlueprintDslOps& NativeOps()
	{
		static FBlueprintDslOps Ops;
		return Ops;
	}

	UBlueprint* RequireBlueprint(UObject* Asset, FGraphDslError& OutError)
	{
		UBlueprint* Blueprint = Asset ? Cast<UBlueprint>(Asset) : nullptr;
		if (const UWorld* World = Cast<UWorld>(Asset); World && World->PersistentLevel)
		{
			// Unloaded or not yet created, the Level Blueprint is named after the map's package, as ULevel names it.
			const ULevelScriptBlueprint* LevelScript = World->PersistentLevel->GetLevelScriptBlueprint(/*bDontCreate*/ true);
			const FString LevelScriptPath = LevelScript ? LevelScript->GetPathName() : FString::Printf(TEXT("%s.%s"),
				*World->PersistentLevel->GetPathName(), *FPackageName::GetShortName(World->GetPackage()->GetFName().GetPlainNameString()));
			OutError = FGraphDslError::Make(ErrorCodes::WrongAssetClass, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("\"%s\" is a map; its Level Blueprint is at '%s'."), *World->GetPathName(), *LevelScriptPath));
			return nullptr;
		}
		if (!Blueprint)
		{
			OutError = FGraphDslError::Make(ErrorCodes::WrongAssetClass, EGraphDslErrorKind::BadArgs,
				FString::Printf(TEXT("Asset is not a Blueprint: %s"), Asset ? *Asset->GetPathName() : TEXT("None")));
			return nullptr;
		}
		if (!UE::BlueprintDsl::IsServedBlueprintClass(Blueprint->GetClass()))
		{
			OutError = FGraphDslError::Make(ErrorCodes::UnsupportedAssetClass, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("\"%s\" assets are not supported by the blueprint domain; supported: %s."),
				*Blueprint->GetClass()->GetName(), *FString::Join(UE::BlueprintDsl::GetServedBlueprintClassDisplayNames(), TEXT(", "))));
			return nullptr;
		}
		if (Blueprint->IsA<ULevelScriptBlueprint>() && !UE::BlueprintDsl::IsLevelOpenInEditor(Blueprint->GetTypedOuter<ULevel>()))
		{
			OutError = FGraphDslError::Make(ErrorCodes::LevelNotOpen, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("\"%s\" belongs to a level that isn't open in the editor; open the map first."),
				*Blueprint->GetName()));
			return nullptr;
		}
		// Macro libraries contain only macro graphs, which the DSL cannot represent.
		if (Blueprint->BlueprintType == BPTYPE_MacroLibrary)
		{
			OutError = FGraphDslError::Make(ErrorCodes::MacroLibraryUnsupported, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("\"%s\" is a macro library; macro graphs have no Graph DSL representation."),
				*Blueprint->GetName()));
			return nullptr;
		}
		return Blueprint;
	}

	bool ResolveScope(FBlueprintDslOps& Ops, UObject* Asset, const FString& Scope,
		TArray<TPair<UEdGraph*, FString>>& OutTargets, FGraphDslError& OutError)
	{
		const TArray<FBlueprintDslGraphInfo> Infos = Ops.GetGraphInfos(Asset);
		if (Scope.IsEmpty())
		{
			for (const FBlueprintDslGraphInfo& Info : Infos)
			{
				OutTargets.Emplace(ToRawPtr(Info.Graph), FString());
			}
			return true;
		}
		const TArray<FString> Segments = Names::SplitScopeSegments(Scope);
		if (Segments.Num() > 2)
		{
			OutError = FGraphDslError::Make(ErrorCodes::MalformedScope, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("Scope \"%s\" has too many segments; use \"\", \"GraphName\", or \"GraphName/EntryName\"."), *Scope));
			return false;
		}
		UEdGraph* Graph = nullptr;
		for (const FBlueprintDslGraphInfo& Info : Infos)
		{
			if (Names::EqualsNoCase(Info.Name, Segments[0]))
			{
				Graph = Info.Graph;
				break;
			}
		}
		const UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
		if (!Graph && Blueprint)
		{
			for (const UEdGraph* TopLevel : UE::BlueprintDsl::GetTopLevelGraphs(*Blueprint))
			{
				if (Names::EqualsNoCase(TopLevel->GetName(), Segments[0]) && !UE::BlueprintDsl::IsServedGraph(*Blueprint, *TopLevel))
				{
					OutError = FGraphDslError::Make(ErrorCodes::UnsupportedGraph, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("Graph \"%s\" isn't a Blueprint script graph (schema %s) and has no Graph DSL representation."),
						*TopLevel->GetName(), TopLevel->Schema ? *TopLevel->Schema->GetName() : TEXT("None")));
					return false;
				}
			}
		}
		if (!Graph)
		{
			// List scope-ready spellings, so names containing '/' arrive pre-encoded.
			TArray<FString> Available;
			for (const FBlueprintDslGraphInfo& Info : Infos)
			{
				Available.Add(Names::EncodeScopeSegment(Info.Name));
			}
			OutError = FGraphDslError::Make(ErrorCodes::UnknownScopeSegment, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("No graph named \"%s\" in this Blueprint. Available: %s"), *Segments[0], *NameListText(Available)));
			return false;
		}
		OutTargets.Emplace(Graph, Segments.Num() == 2 ? Segments[1] : FString());
		return true;
	}

	FBlueprintDslOps* GranularOps(UObject* Asset)
	{
		FGraphDslError Discard;
		return RequireBlueprint(Asset, Discard) && !FBlueprintDslDomain::Get().FindMutationRefusal(Asset) ? &NativeOps() : nullptr;
	}

	namespace
	{
		// Raise each graph selected by the scope, preserving graph order.
		bool RaiseBlueprintForms(UObject* Asset, const FString& Scope, TArray<FDslForm>& OutForms, FGraphDslError& OutError)
		{
			check(IsInGameThread());

			FBlueprintDslOps* Ops = &NativeOps();
			if (!RequireBlueprint(Asset, OutError))
			{
				return false;
			}
			TArray<TPair<UEdGraph*, FString>> Targets;
			if (!ResolveScope(*Ops, Asset, Scope, Targets, OutError))
			{
				return false;
			}
			OutForms.Reset();
			// A multi-graph read reports every broken graph under the first error kind.
			FGraphDslError Combined;
			bool bAnyFailed = false;
			for (const TPair<UEdGraph*, FString>& Target : Targets)
			{
				FBlueprintDslRaise::FSetup Setup;
				Setup.Ops = Ops;
				Setup.Graph = Target.Key;
				Setup.bWithTypePins = true;
				Setup.bWithCommentBoxes = true;
				Setup.bWithCreateDelegate = true;
				FBlueprintDslRaise Raiser(Setup);
				TArray<FDslForm> GraphForms;
				FGraphDslError GraphError;
				if (!Raiser.Raise(Target.Value, /*bAllowUnresolved*/ false, GraphForms, GraphError))
				{
					if (Targets.Num() == 1)
					{
						OutError = MoveTemp(GraphError);
						return false;
					}
					if (!bAnyFailed)
					{
						Combined.Kind = GraphError.Kind;
					}
					bAnyFailed = true;
					const FString GraphName = Target.Key ? Target.Key->GetName() : FString();
					for (FGraphDslErrorItem& Item : GraphError.Items)
					{
						if (Item.Context.IsEmpty())
						{
							Item.Context = GraphName;
						}
						Combined.Items.Add(MoveTemp(Item));
					}
					continue;
				}
				OutForms.Append(MoveTemp(GraphForms));
			}
			if (bAnyFailed)
			{
				OutError = MoveTemp(Combined);
				return false;
			}
			return true;
		}
	}

	FBlueprintDslDomain::FBlueprintDslDomain()
	{
		Info.DomainName = TEXT("blueprint");
		Info.AssetClasses = UE::BlueprintDsl::GetServedBlueprintClasses();
		// Entries are keyed by head and name; statement-body edits require a full rebuild.
		Info.ContainerHeads = { TEXT("event"), TEXT("fn") };
		Info.Vocabulary = { TEXT("event"), TEXT("fn") };
		Info.MetaKeywords = Meta::Keywords();
		Info.AcceptedCoreMetaKeywords = { TEXT("pos"), TEXT("pinned") };
		Info.bExecStatementBodies = true;
		Info.DialectDocs = UsageDocs();
		// Blueprint layout handles execution flow and authored :!pos values.
		Info.bDomainOwnsLayout = true;

		ChangeTracker.Subscribe = [this](UBlueprint& Blueprint)
		{
			FBpChangeHandles Handles;
			Handles.Changed = Blueprint.OnChanged().AddRaw(this, &FBlueprintDslDomain::OnBlueprintEvent);
			Handles.Compiled = Blueprint.OnCompiled().AddRaw(this, &FBlueprintDslDomain::OnBlueprintEvent);
			return Handles;
		};
		ChangeTracker.Unsubscribe = [](UBlueprint& Blueprint, const FBpChangeHandles& Handles)
		{
			Blueprint.OnChanged().Remove(Handles.Changed);
			Blueprint.OnCompiled().Remove(Handles.Compiled);
		};
	}

	const FGraphDslDomainInfo& FBlueprintDslDomain::GetInfo() const
	{
		return Info;
	}

	FBlueprintDslDomain& FBlueprintDslDomain::Get()
	{
		static FBlueprintDslDomain Domain;
		return Domain;
	}

	bool FBlueprintDslDomain::Raise(UObject* Asset, const FString& Scope, TArray<FDslForm>& OutForms, FGraphDslError& OutError)
	{
		// Raising probes pin sets with a net-zero mutation; a read must not stale other sessions on the asset.
		TGuardValue<bool> SuppressTracking(bSuppressChangeTracking, true);
		return RaiseBlueprintForms(Asset, Scope, OutForms, OutError);
	}

	bool FBlueprintDslDomain::Lower(UObject* Asset, const FString& Scope, const TArray<FDslForm>& Forms, TArray<FString>& OutWarnings, FGraphDslError& OutError)
	{
		if (const FGraphDslError* Refusal = FindMutationRefusal(Asset))
		{
			OutError = *Refusal;
			return false;
		}
		return LowerBlueprintForms(Asset, Scope, Forms, OutWarnings, OutError);
	}

	EGraphDslOpResult FBlueprintDslDomain::LowerEntry(UObject* Asset, const FGraphDslOpContext& Ctx, const FDslForm& EntryForm, TArray<FString>& OutWarnings, FGraphDslError& OutError)
	{
		if (const FGraphDslError* Refusal = FindMutationRefusal(Asset))
		{
			OutError = *Refusal;
			return EGraphDslOpResult::Failed;
		}
		switch (LowerEntryBlueprintForms(Asset, Ctx.Scope, Ctx.Entry, EntryForm, OutWarnings, OutError))
		{
		case EBpLowerEntryStatus::Succeeded:
			return EGraphDslOpResult::Succeeded;
		case EBpLowerEntryStatus::Failed:
			return EGraphDslOpResult::Failed;
		default:
			return EGraphDslOpResult::NotImplemented;
		}
	}

	// Lowering

	namespace
	{
		bool EntryFormsOf(const TArray<FDslForm>& Forms, TArray<Forms::FDslDocument>& OutEntries, FGraphDslError& OutError)
		{
			if (!Forms::PartitionDocuments(Forms, { TEXT("event"), TEXT("fn") }, OutEntries, OutError))
			{
				return false;
			}
			TSet<FString> Seen; // Case-insensitive "head\x1fname" keys.
			for (Forms::FDslDocument& Entry : OutEntries)
			{
				const FString Key = FString::Printf(TEXT("%s\x1f%s"), *Entry.Head, *Entry.Name);
				if (Seen.Contains(Key))
				{
					OutError = FGraphDslError::Make(ErrorCodes::DuplicateDocument, EGraphDslErrorKind::BadArgs,
						FString::Printf(TEXT("duplicate (%s %s ...) form (names compare case-insensitively)."),
							*Entry.Head, *Entry.Name.Left(128)),
						Entry.Name.Left(128), Entry.Form->Line);
					return false;
				}
				Seen.Add(Key);
			}
			return true;
		}

		TArray<FString> EntryLabelsIn(FBlueprintDslOps& Ops, UEdGraph* Graph)
		{
			TArray<FString> Labels;
			for (UEdGraphNode* Node : Ops.GetNodes(Graph))
			{
				const FBlueprintDslNodeInfo Info = Ops.GetNodeInfo(Node);
				if (IsEntryNode(Info))
				{
					Labels.Add(EntryLabelFor(Info));
				}
			}
			return Labels;
		}
	}

	UEdGraph* FindEntryGraphIn(FBlueprintDslOps& Ops, const TArray<FBlueprintDslGraphInfo>& Infos, const FString& EntryName)
	{
		for (const FBlueprintDslGraphInfo& Info : Infos)
		{
			for (const FString& Label : EntryLabelsIn(Ops, Info.Graph))
			{
				if (Names::EqualsNoCase(Label, EntryName))
				{
					return Info.Graph;
				}
			}
		}
		return nullptr;
	}

	UEdGraph* FindFunctionGraphIn(FBlueprintDslOps& Ops, const TArray<FBlueprintDslGraphInfo>& Infos, const FString& FnName)
	{
		for (const FBlueprintDslGraphInfo& Info : Infos)
		{
			if (Info.bFunctionGraph && Names::EqualsNoCase(Info.Name, FnName))
			{
				return Info.Graph;
			}
		}
		for (const FBlueprintDslGraphInfo& Info : Infos)
		{
			if (Info.bFunctionGraph)
			{
				for (const FString& Label : EntryLabelsIn(Ops, Info.Graph))
				{
					if (Names::EqualsNoCase(Label, FnName))
					{
						return Info.Graph;
					}
				}
			}
		}
		return nullptr;
	}

	namespace
	{
		FString TargetGraphNamesRepr(const TArray<FBlueprintDslGraphInfo>& Infos)
		{
			TArray<FString> Names;
			for (const FBlueprintDslGraphInfo& Info : Infos)
			{
				Names.Add(Info.Name);
			}
			return NameListText(Names);
		}
	}

	UEdGraphNode* EntryNodeByLabel(FBlueprintDslOps& Ops, UEdGraph* Graph, const FString& Label)
	{
		for (UEdGraphNode* Node : Ops.GetNodes(Graph))
		{
			const FBlueprintDslNodeInfo Info = Ops.GetNodeInfo(Node);
			if (IsEntryNode(Info) && Names::EqualsNoCase(EntryLabelFor(Info), Label))
			{
				return Node;
			}
		}
		return nullptr;
	}

	namespace
	{
		// Order written entries by text, then untouched entries by position and label.
		TArray<UEdGraphNode*> EntryNodesInBandOrder(FBlueprintDslOps& Ops, UEdGraph* Graph, const TArray<FString>& WrittenLabels)
		{
			TArray<TPair<FString, UEdGraphNode*>> ByLabel; // First node for each lowercase label.
			TMap<FString, int32> LabelIndex;
			for (UEdGraphNode* Node : Ops.GetNodes(Graph))
			{
				const FBlueprintDslNodeInfo Info = Ops.GetNodeInfo(Node);
				if (IsEntryNode(Info))
				{
					const FString Lowered = EntryLabelFor(Info).ToLower();
					if (!LabelIndex.Contains(Lowered))
					{
						LabelIndex.Add(Lowered, ByLabel.Num());
						ByLabel.Emplace(Lowered, Node);
					}
				}
			}
			TArray<UEdGraphNode*> Ordered;
			TSet<FString> Used;
			for (const FString& Label : WrittenLabels)
			{
				const FString Lowered = Label.ToLower();
				const int32* Index = LabelIndex.Find(Lowered);
				if (Index && !Used.Contains(Lowered))
				{
					Used.Add(Lowered);
					Ordered.Add(ByLabel[*Index].Value);
				}
			}
			TArray<TPair<FString, UEdGraphNode*>> Kept;
			for (const TPair<FString, UEdGraphNode*>& Pair : ByLabel)
			{
				if (!Used.Contains(Pair.Key))
				{
					Kept.Add(Pair);
				}
			}
			TMap<UEdGraphNode*, FIntPoint> KeptPos;
			for (const TPair<FString, UEdGraphNode*>& Pair : Kept)
			{
				KeptPos.Add(Pair.Value, Ops.GetNodeInfo(Pair.Value).Position);
			}
			Kept.Sort([&KeptPos](const TPair<FString, UEdGraphNode*>& A, const TPair<FString, UEdGraphNode*>& B)
			{
				const FIntPoint PosA = KeptPos.FindChecked(A.Value);
				const FIntPoint PosB = KeptPos.FindChecked(B.Value);
				if (PosA.Y != PosB.Y)
				{
					return PosA.Y < PosB.Y;
				}
				if (PosA.X != PosB.X)
				{
					return PosA.X < PosB.X;
				}
				return FPlatformString::Strcmp(*A.Key, *B.Key) < 0;
			});
			for (const TPair<FString, UEdGraphNode*>& Pair : Kept)
			{
				Ordered.Add(Pair.Value);
			}
			return Ordered;
		}

		// Preserve an entry's position, or place a new entry below existing content.
		FIntPoint EntryRebuildAnchor(FBlueprintDslOps& Ops, UEdGraph* Graph, const FString& EntryName)
		{
			if (UEdGraphNode* Node = EntryNodeByLabel(Ops, Graph, EntryName))
			{
				return Ops.GetNodeInfo(Node).Position;
			}
			TOptional<int32> MaxY;
			for (UEdGraphNode* Other : Ops.GetNodes(Graph))
			{
				const int32 Y = Ops.GetNodeInfo(Other).Position.Y;
				MaxY = MaxY.IsSet() ? FMath::Max(MaxY.GetValue(), Y) : Y;
			}
			return MaxY.IsSet() ? FIntPoint(0, MaxY.GetValue() + 600) : FIntPoint(0, 0);
		}

		// Compiling can reset component-bound event positions, which also changes entry order.
		TArray<TPair<UEdGraphNode*, FIntPoint>> SnapshotEntryPositions(FBlueprintDslOps& Ops, UObject* Asset)
		{
			TArray<TPair<UEdGraphNode*, FIntPoint>> Snapshot;
			for (const FBlueprintDslGraphInfo& Info : Ops.GetGraphInfos(Asset))
			{
				for (UEdGraphNode* Node : Ops.GetNodes(Info.Graph))
				{
					const FBlueprintDslNodeInfo NodeInfo = Ops.GetNodeInfo(Node);
					if (IsEntryNode(NodeInfo))
					{
						Snapshot.Emplace(Node, NodeInfo.Position);
					}
				}
			}
			return Snapshot;
		}

		// Ignore entries deleted after the snapshot.
		void RestoreNodePositions(const TArray<TPair<UEdGraphNode*, FIntPoint>>& Snapshot)
		{
			for (const TPair<UEdGraphNode*, FIntPoint>& Restore : Snapshot)
			{
				if (IsValid(Restore.Key))
				{
					Restore.Key->Modify();
					Restore.Key->NodePosX = Restore.Value.X;
					Restore.Key->NodePosY = Restore.Value.Y;
				}
			}
		}

		// Compile without changing entry positions.
		FBlueprintDslCompileResult CompileKeepingEntryPositions(FBlueprintDslOps& Ops, UObject* Asset)
		{
			const TArray<TPair<UEdGraphNode*, FIntPoint>> Snapshot = SnapshotEntryPositions(Ops, Asset);
			const FBlueprintDslCompileResult Result = Ops.CompileBlueprint(Asset);
			RestoreNodePositions(Snapshot);
			return Result;
		}

		struct FLowerJob
		{
			UEdGraph* Graph = nullptr;
			TArray<FDslForm> Forms;
			FString EntryName;
		};

		// Lower each graph, restore entry positions, and apply layout. Layout failures warn.
		bool RunLower(FBlueprintDslOps& Ops, UObject* Asset, const TArray<FBlueprintDslGraphInfo>& Infos,
			const TArray<FLowerJob>& Plan, TArray<FString>& OutWarnings, FGraphDslError& OutError,
			bool* bOutScopedEntryOverlap = nullptr)
		{
			// Lowering may compile and reset entries that are not part of this write.
			const TArray<TPair<UEdGraphNode*, FIntPoint>> EntrySnapshot = SnapshotEntryPositions(Ops, Asset);

			struct FLayoutJob
			{
				UEdGraph* Graph = nullptr;
				TArray<FString> Written;
				TSet<FString> Pinned;
				FString EntryName;
				TOptional<FIntPoint> Anchor;
			};
			TArray<TPair<UEdGraphNode*, FIntPoint>> Placed;
			TArray<FLayoutJob> LayoutJobs;
			for (const FLowerJob& Job : Plan)
			{
				FLayoutJob LayoutJob;
				LayoutJob.Graph = Job.Graph;
				LayoutJob.EntryName = Job.EntryName;
				if (!Job.EntryName.IsEmpty())
				{
					LayoutJob.Anchor = EntryRebuildAnchor(Ops, Job.Graph, Job.EntryName);
				}
				FBlueprintDslLower::FSetup Setup;
				Setup.Ops = &Ops;
				Setup.Graph = Job.Graph;
				Setup.bWithDeleteNode = true;
				Setup.bWithCommentBoxes = true;
				Setup.bWithNotes = true;
				Setup.bWithPurity = true;
				Setup.bWithGrowPin = true;
				Setup.bWithCreateDelegate = true;
				FBlueprintDslLower Lower(Setup);
				if (!Lower.LowerForms(Job.Forms, Job.EntryName, OutError))
				{
					if (bOutScopedEntryOverlap != nullptr)
					{
						*bOutScopedEntryOverlap = Lower.bScopedEntryOverlap;
					}
					return false;
				}
				OutWarnings.Append(Lower.Warnings);
				Placed.Append(Lower.PlacedEntries);
				for (const FDslForm& Form : Job.Forms)
				{
					FString Name;
					if (Form.Items.Num() < 2 || !Forms::TryNameText(Form.Items[1], Name))
					{
						continue;
					}
					LayoutJob.Written.Add(Name);
				}
				LayoutJob.Pinned = Lower.AuthoredPosPaths;
				LayoutJobs.Add(MoveTemp(LayoutJob));
			}

			// Written entry positions override their snapshotted positions.
			RestoreNodePositions(EntrySnapshot);
			RestoreNodePositions(Placed);

			for (const FLayoutJob& Job : LayoutJobs)
			{
				const FString GraphName = Job.Graph->GetName();
				FString LayoutError;
				if (!Job.EntryName.IsEmpty())
				{
					// Entry rebuilds preserve sibling geometry.
					UEdGraphNode* EntryNode = EntryNodeByLabel(Ops, Job.Graph, Job.EntryName);
					if (EntryNode)
					{
						if (!LayoutGraph(Ops, Job.Graph, { EntryNode }, Job.Pinned, EntryNode, Job.Anchor, LayoutError))
						{
							OutWarnings.Add(FString::Printf(
								TEXT("auto-layout skipped for graph \"%s\": %s"), *GraphName, *LayoutError));
						}
					}
					else
					{
						OutWarnings.Add(FString::Printf(
							TEXT("auto-layout skipped for graph \"%s\": entry \"%s\" not found after the rebuild"),
							*GraphName, *Job.EntryName));
					}
				}
				else
				{
					const TArray<UEdGraphNode*> BandOrder = EntryNodesInBandOrder(Ops, Job.Graph, Job.Written);
					if (!LayoutGraph(Ops, Job.Graph, BandOrder, Job.Pinned, nullptr, TOptional<FIntPoint>(), LayoutError))
					{
						OutWarnings.Add(FString::Printf(
							TEXT("auto-layout skipped for graph \"%s\": %s"), *GraphName, *LayoutError));
					}
				}
			}
			return true;
		}

		// Writes update named entries without deleting omitted entries.
		TArray<FString> UpsertWarnings(FBlueprintDslOps& Ops, const TArray<FBlueprintDslGraphInfo>& Infos,
			const TArray<UEdGraph*>& GraphsWritten, const TArray<Forms::FDslDocument>& Entries)
		{
			TSet<FString> Named;
			for (const Forms::FDslDocument& Entry : Entries)
			{
				Named.Add(Entry.Name.ToLower());
			}
			auto IsFunctionGraph = [&Infos](UEdGraph* Graph)
			{
				for (const FBlueprintDslGraphInfo& Info : Infos)
				{
					if (Info.Graph == Graph)
					{
						return Info.bFunctionGraph;
					}
				}
				return false;
			};
			TArray<FString> Warnings;
			for (UEdGraph* Graph : GraphsWritten)
			{
				const TCHAR* Head = IsFunctionGraph(Graph) ? TEXT("fn") : TEXT("event");
				for (const FString& Label : EntryLabelsIn(Ops, Graph))
				{
					if (!Named.Contains(Label.ToLower()))
					{
						Warnings.Add(UpsertKeptWarning(
							FString::Printf(TEXT("entry \"%s\" in graph \"%s\""), *Label, *Graph->GetName()),
							Head, Label));
					}
				}
			}
			return Warnings;
		}
	}

	bool LowerBlueprintForms(UObject* Asset, const FString& Scope, const TArray<FDslForm>& Forms,
		TArray<FString>& OutWarnings, FGraphDslError& OutError)
	{
		check(IsInGameThread());

		FBlueprintDslOps* Ops = &NativeOps();
		if (!RequireBlueprint(Asset, OutError))
		{
			return false;
		}
		TArray<Forms::FDslDocument> Entries;
		if (!EntryFormsOf(Forms, Entries, OutError))
		{
			return false;
		}
		const TArray<FBlueprintDslGraphInfo> Infos = Ops->GetGraphInfos(Asset);

		TArray<FLowerJob> Plan;
		TArray<UEdGraph*> WarnGraphs;
		if (Scope.IsEmpty())
		{
			// Functions target their graph; events stay on their page or use the first page.
			TArray<const FBlueprintDslGraphInfo*> Pages;
			for (const FBlueprintDslGraphInfo& Info : Infos)
			{
				if (!Info.bFunctionGraph)
				{
					Pages.Add(&Info);
				}
			}
			TMap<FString, int32> JobIndexByPath;
			auto AddToPlan = [&Plan, &JobIndexByPath](UEdGraph* Graph, const FDslForm& Form)
			{
				const FString Key = Graph->GetPathName();
				int32* Index = JobIndexByPath.Find(Key);
				if (!Index)
				{
					FLowerJob Job;
					Job.Graph = Graph;
					Index = &JobIndexByPath.Add(Key, Plan.Add(MoveTemp(Job)));
				}
				Plan[*Index].Forms.Add(Form);
			};
			for (const Forms::FDslDocument& Entry : Entries)
			{
				if (Entry.Head.Equals(TEXT("fn"), ESearchCase::CaseSensitive))
				{
					UEdGraph* Graph = FindFunctionGraphIn(*Ops, Infos, Entry.Name);
					if (!Graph)
					{
						// The syntax is valid, but the target graph must already exist.
						OutError = FGraphDslError::Make(ErrorCodes::FnGraphMissing, EGraphDslErrorKind::ApplyFailed, FString::Printf(
							TEXT("(fn %s ...): no function graph named \"%s\" exists in this Blueprint. Create the function first. Graphs: %s"),
							*Entry.Name, *Entry.Name, *TargetGraphNamesRepr(Infos)), Entry.Name, Entry.Form->Line);
						return false;
					}
					AddToPlan(Graph, *Entry.Form);
				}
				else
				{
					if (Pages.IsEmpty())
					{
						OutError = FGraphDslError::Make(ErrorCodes::NoEventGraph, EGraphDslErrorKind::ApplyFailed,
							FString::Printf(TEXT("(event %s ...): this Blueprint has no event graph."), *Entry.Name),
							Entry.Name, Entry.Form->Line);
						return false;
					}
					UEdGraph* Owner = nullptr;
					for (const FBlueprintDslGraphInfo* Page : Pages)
					{
						for (const FString& Label : EntryLabelsIn(*Ops, Page->Graph))
						{
							if (Names::EqualsNoCase(Label, Entry.Name))
							{
								Owner = Page->Graph;
								break;
							}
						}
						if (Owner)
						{
							break;
						}
					}
					AddToPlan(Owner ? Owner : ToRawPtr(Pages[0]->Graph), *Entry.Form);
				}
			}
			// Omitted-entry warnings cover the whole asset.
			for (const FBlueprintDslGraphInfo& Info : Infos)
			{
				WarnGraphs.Add(Info.Graph);
			}
		}
		else
		{
			TArray<TPair<UEdGraph*, FString>> Targets;
			if (!ResolveScope(*Ops, Asset, Scope, Targets, OutError))
			{
				return false;
			}
			UEdGraph* Graph = Targets[0].Key;
			const FString Entry = Targets[0].Value;
			if (!Entry.IsEmpty())
			{
				if (!Forms::MatchScopedDocument(Entries, Scope, Entry, FString(), OutError))
				{
					return false;
				}
			}
			FLowerJob Job;
			Job.Graph = Graph;
			for (const Forms::FDslDocument& EntryRef : Entries)
			{
				Job.Forms.Add(*EntryRef.Form);
			}
			Job.EntryName = Entry;
			Plan.Add(MoveTemp(Job));
			if (Entry.IsEmpty())
			{
				WarnGraphs.Add(Graph);
			}
		}

		TArray<FString> RunWarnings;
		if (!RunLower(*Ops, Asset, Infos, Plan, RunWarnings, OutError))
		{
			return false;
		}
		OutWarnings.Append(UpsertWarnings(*Ops, Infos, WarnGraphs, Entries));
		OutWarnings.Append(RunWarnings);
		return true;
	}

	EBpLowerEntryStatus LowerEntryBlueprintForms(UObject* Asset, const FString& Scope, const FString& Entry,
		const FDslForm& EntryForm, TArray<FString>& OutWarnings, FGraphDslError& OutError)
	{
		check(IsInGameThread());

		FBlueprintDslOps* Ops = &NativeOps();
		if (!RequireBlueprint(Asset, OutError))
		{
			return EBpLowerEntryStatus::Failed;
		}
		TArray<FDslForm> Forms;
		Forms.Add(EntryForm);
		TArray<Forms::FDslDocument> Entries;
		if (!EntryFormsOf(Forms, Entries, OutError))
		{
			return EBpLowerEntryStatus::Failed;
		}
		if (Entries.Num() != 1)
		{
			// A full rebuild handles shapes other than one entry.
			return EBpLowerEntryStatus::NotImplemented;
		}
		const Forms::FDslDocument& EntryRef = Entries[0];
		if (!Names::EqualsNoCase(EntryRef.Name, Entry))
		{
			return EBpLowerEntryStatus::NotImplemented;
		}

		const TArray<FBlueprintDslGraphInfo> Infos = Ops->GetGraphInfos(Asset);
		UEdGraph* Graph = nullptr;
		if (!Scope.IsEmpty())
		{
			// The first scope segment selects the graph; re-encode it for the nested resolve.
			const TArray<FString> Segments = Names::SplitScopeSegments(Scope);
			TArray<TPair<UEdGraph*, FString>> Targets;
			if (!ResolveScope(*Ops, Asset, Names::EncodeScopeSegment(Segments[0]), Targets, OutError))
			{
				return EBpLowerEntryStatus::Failed;
			}
			Graph = Targets[0].Key;
		}
		else if (EntryRef.Head.Equals(TEXT("fn"), ESearchCase::CaseSensitive))
		{
			// Do not confuse a function with a same-named custom event.
			Graph = FindFunctionGraphIn(*Ops, Infos, EntryRef.Name);
			if (!Graph)
			{
				OutError = FGraphDslError::Make(ErrorCodes::FnGraphMissing, EGraphDslErrorKind::ApplyFailed, FString::Printf(
					TEXT("(fn %s ...): no function graph named \"%s\" exists in this Blueprint. Create the function first. Graphs: %s"),
					*EntryRef.Name, *EntryRef.Name, *TargetGraphNamesRepr(Infos)), EntryRef.Name, EntryRef.Form->Line);
				return EBpLowerEntryStatus::Failed;
			}
		}
		else
		{
			Graph = FindEntryGraphIn(*Ops, Infos, EntryRef.Name);
			if (!Graph)
			{
				const FBlueprintDslGraphInfo* FirstPage = nullptr;
				for (const FBlueprintDslGraphInfo& Info : Infos)
				{
					if (!Info.bFunctionGraph)
					{
						FirstPage = &Info;
						break;
					}
				}
				if (!FirstPage)
				{
					OutError = FGraphDslError::Make(ErrorCodes::NoEventGraph, EGraphDslErrorKind::ApplyFailed,
						FString::Printf(TEXT("(event %s ...): this Blueprint has no event graph."), *EntryRef.Name),
						EntryRef.Name, EntryRef.Form->Line);
					return EBpLowerEntryStatus::Failed;
				}
				Graph = FirstPage->Graph;
			}
		}

		FLowerJob Job;
		Job.Graph = Graph;
		Job.Forms.Add(*EntryRef.Form);
		Job.EntryName = EntryRef.Name;
		TArray<FLowerJob> Plan;
		Plan.Add(MoveTemp(Job));
		TArray<FString> RunWarnings;
		bool bScopedEntryOverlap = false;
		if (!RunLower(*Ops, Asset, Infos, Plan, RunWarnings, OutError, &bScopedEntryOverlap))
		{
			// Shared entry graphs require whole-document lowering.
			if (bScopedEntryOverlap)
			{
				return EBpLowerEntryStatus::NotImplemented;
			}
			return EBpLowerEntryStatus::Failed;
		}
		OutWarnings.Append(RunWarnings);
		return EBpLowerEntryStatus::Succeeded;
	}

	EGraphDslDeleteEntry FBlueprintDslDomain::DeleteEntry(UObject* Asset, const FString& Scope, const FString& Head, const FString& Name, FGraphDslError& OutError)
	{
		if (!RequireBlueprint(Asset, OutError))
		{
			return EGraphDslDeleteEntry::Failed;
		}
		if (const FGraphDslError* Refusal = FindMutationRefusal(Asset))
		{
			OutError = *Refusal;
			return EGraphDslDeleteEntry::Failed;
		}
		FBlueprintDslOps* Ops = &NativeOps();
		const TArray<FBlueprintDslGraphInfo> Infos = Ops->GetGraphInfos(Asset);

		// Deleting a function removes its graph; scope does not affect function routing.
		if (Head.Equals(TEXT("fn"), ESearchCase::CaseSensitive))
		{
			UEdGraph* Graph = FindFunctionGraphIn(*Ops, Infos, Name);
			if (!Graph)
			{
				return EGraphDslDeleteEntry::NotFound;
			}
			// The mutation preflight covered only the scoped graphs, and this graph can be outside them.
			if (Asset->IsA<ULevelScriptBlueprint>())
			{
				const UEdGraph* const Graphs[] = { Graph };
				if (!CheckNoLevelActorReferences(Graphs, /*ScopeNodes*/ nullptr, OutError))
				{
					return EGraphDslDeleteEntry::Failed;
				}
			}
			// An animation node can bind a property to a function of an Animation Blueprint, and the compile check that follows a write
			// reports a binding that no longer resolves as a warning, so the write would succeed and leave the binding broken.
			if (Asset->IsA<UAnimBlueprint>())
			{
				OutError = FGraphDslError::Make(ErrorCodes::GraphDeleteFailed, EGraphDslErrorKind::ApplyFailed, FString::Printf(
					TEXT("(fn %s :!delete): an animation node can bind a property to a function of an Animation Blueprint, so delete it in the editor."), *Name));
				return EGraphDslDeleteEntry::Failed;
			}
			const FBlueprintDslOpResult Result = Ops->DeleteGraph(Graph);
			if (!Result.bSuccess)
			{
				OutError = FGraphDslError::Make(ErrorCodes::GraphDeleteFailed, EGraphDslErrorKind::ApplyFailed, FString::Printf(
					TEXT("(fn %s :!delete): %s"), *Name, *Result.Error));
				return EGraphDslDeleteEntry::Failed;
			}
			return EGraphDslDeleteEntry::Deleted;
		}

		// A scope selects the event page; otherwise search all event pages.
		UEdGraph* Graph = nullptr;
		UEdGraphNode* Entry = nullptr;
		if (!Scope.IsEmpty())
		{
			TArray<TPair<UEdGraph*, FString>> Targets;
			if (!ResolveScope(*Ops, Asset, Scope, Targets, OutError))
			{
				return EGraphDslDeleteEntry::Failed;
			}
			if (Targets.Num() != 1)
			{
				OutError = FGraphDslError::Make(ErrorCodes::EventDeleteNeedsScope, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("(event %s :!delete) needs a single-graph scope or a whole-asset write."), *Name));
				return EGraphDslDeleteEntry::Failed;
			}
			Graph = Targets[0].Key;
			Entry = EntryNodeByLabel(*Ops, Graph, Name);
		}
		else
		{
			for (const FBlueprintDslGraphInfo& GraphInfo : Infos)
			{
				if (GraphInfo.bFunctionGraph)
				{
					continue;
				}
				Entry = EntryNodeByLabel(*Ops, GraphInfo.Graph, Name);
				if (Entry)
				{
					Graph = GraphInfo.Graph;
					break;
				}
			}
		}
		if (!Entry || !Graph)
		{
			return EGraphDslDeleteEntry::NotFound;
		}

		// Delete the full connected subgraph unless it reaches another entry.
		auto InfoFor = [Ops](const UEdGraphNode* Node)
		{
			return Ops->GetNodeInfo(const_cast<UEdGraphNode*>(Node));
		};
		const TSet<const UEdGraphNode*> Doomed = UndirectedReachableNodes(Entry, InfoFor);
		for (const UEdGraphNode* Node : Doomed)
		{
			if (Node == Entry)
			{
				continue;
			}
			const FBlueprintDslNodeInfo NodeInfo = InfoFor(Node);
			if (IsEntryNode(NodeInfo))
			{
				OutError = FGraphDslError::Make(ErrorCodes::EntrySharesNodes, EGraphDslErrorKind::ApplyFailed, FString::Printf(
					TEXT("(event %s :!delete): the entry shares nodes with entry \"%s\"; rewrite the graph with a whole write instead of deleting."),
					*Name, *EntryLabelFor(NodeInfo)));
				return EGraphDslDeleteEntry::Failed;
			}
		}

		// Delete boxes only when every registered member is deleted.
		for (UEdGraphNode* Box : Ops->ListCommentBoxes(Graph))
		{
			const TArray<UEdGraphNode*> Members = Ops->GetCommentInfo(Box).RegisteredMembers;
			bool bAllDoomed = Members.Num() > 0;
			for (UEdGraphNode* Member : Members)
			{
				bAllDoomed &= Doomed.Contains(Member);
			}
			if (bAllDoomed)
			{
				Ops->RemoveCommentBox(Box);
			}
		}
		for (const UEdGraphNode* Node : Doomed)
		{
			const FBlueprintDslOpResult Result = Ops->DeleteNode(const_cast<UEdGraphNode*>(Node));
			if (!Result.bSuccess)
			{
				OutError = FGraphDslError::Make(ErrorCodes::NodeDeleteFailed, EGraphDslErrorKind::ApplyFailed, FString::Printf(
					TEXT("(event %s :!delete): %s"), *Name, *Result.Error));
				return EGraphDslDeleteEntry::Failed;
			}
		}
		return EGraphDslDeleteEntry::Deleted;
	}

	// Mutation lifecycle

	const FGraphDslError* FBlueprintDslDomain::FindMutationRefusal(const UObject* Asset)
	{
		const FBpMutationScratch* Scratch = FindScratch(Asset);
		return Scratch && Scratch->LevelActorRefusal.IsSet() ? &Scratch->LevelActorRefusal.GetValue() : nullptr;
	}

	void FBlueprintDslDomain::OnBeginMutation(UBlueprint* Blueprint, const FString& Scope)
	{
		FBlueprintDslOps* Ops = GranularOps(Blueprint);
		if (!Ops)
		{
			return;
		}
		// Lowering deletes stale nodes, so a level actor reference must be refused before it can be dropped unseen.
		if (Blueprint->IsA<ULevelScriptBlueprint>())
		{
			TArray<const UEdGraph*> Graphs;
			if (Scope.IsEmpty())
			{
				for (const FBlueprintDslGraphInfo& GraphInfo : Ops->GetGraphInfos(Blueprint))
				{
					Graphs.Add(GraphInfo.Graph);
				}
			}
			else
			{
				TArray<TPair<UEdGraph*, FString>> Targets;
				FGraphDslError ScopeError;
				if (ResolveScope(*Ops, Blueprint, Scope, Targets, ScopeError))
				{
					for (const TPair<UEdGraph*, FString>& Target : Targets)
					{
						Graphs.Add(Target.Key);
					}
				}
			}
			FGraphDslError Refusal;
			if (!CheckNoLevelActorReferences(Graphs, /*ScopeNodes*/ nullptr, Refusal))
			{
				ScratchFor(Blueprint).LevelActorRefusal = MoveTemp(Refusal);
				return;
			}
		}
		// Capture existing compile errors without disturbing entry order.
		const FBlueprintDslCompileResult Result = CompileKeepingEntryPositions(*Ops, Blueprint);
		if (Result.bSuccess)
		{
			ScratchFor(Blueprint).BeforeCompileErrors = Result.NodeErrors;
		}
		// Without a successful baseline compile, later errors cannot be attributed to the write.
	}

	void FBlueprintDslDomain::OnEndMutation(UBlueprint* Blueprint, const FString& /*Scope*/, bool bSuccess, FBpMutationScratch* Scratch)
	{
		// Place new nodes after connections reveal their upstream anchors.
		if (!bSuccess || !Scratch || Scratch->PendingPlacements.IsEmpty())
		{
			return;
		}
		FBlueprintDslOps* Ops = GranularOps(Blueprint);
		if (!Ops)
		{
			return;
		}
		TSet<const UEdGraphNode*> Unplaced;
		for (const TWeakObjectPtr<UEdGraphNode>& Weak : Scratch->PendingPlacements)
		{
			if (const UEdGraphNode* Node = Weak.Get())
			{
				Unplaced.Add(Node);
			}
		}
		// Account for the upstream node's estimated width.
		auto EstimatedWidthOf = [&Ops](const FBlueprintDslNodeInfo& Info) -> int32
		{
			int32 MaxIn = 0;
			for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
			{
				MaxIn = FMath::Max(MaxIn, Pin.Name.Len());
			}
			int32 MaxOut = 0;
			for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
			{
				MaxOut = FMath::Max(MaxOut, Pin.Name.Len());
			}
			return LayeredLayout::EstimateNodeSize(
				Info.Title, Info.InputPins.Num(), Info.OutputPins.Num(), MaxIn, MaxOut).X;
		};

		for (const TWeakObjectPtr<UEdGraphNode>& Weak : Scratch->PendingPlacements)
		{
			UEdGraphNode* Node = Weak.Get();
			if (!Node || !Node->GetGraph())
			{
				continue;
			}
			// Detached nodes can remain weak-pointer-valid.
			TArray<UEdGraphNode*> GraphNodes = Ops->GetNodes(Node->GetGraph());
			if (!GraphNodes.Contains(Node))
			{
				continue;
			}
			Unplaced.Remove(Node);

			// Anchor to the rightmost already placed input source.
			const FBlueprintDslNodeInfo NodeInfo = Ops->GetNodeInfo(Node);
			TOptional<FIntPoint> Deepest;
			int32 DeepestWidth = LayeredLayout::NodeWidth;
			for (const FBlueprintDslPinInfo& Pin : NodeInfo.InputPins)
			{
				for (const FBlueprintDslPinRef& Source : Pin.ConnectedPins)
				{
					if (!Source.Node || Source.Node == Node || Unplaced.Contains(Source.Node))
					{
						continue;
					}
					const FBlueprintDslNodeInfo SourceInfo = Ops->GetNodeInfo(Source.Node);
					if (!Deepest.IsSet() || SourceInfo.Position.X > Deepest->X)
					{
						Deepest = SourceInfo.Position;
						DeepestWidth = EstimatedWidthOf(SourceInfo);
					}
				}
			}

			TArray<FIntPoint> Occupied;
			for (UEdGraphNode* Other : GraphNodes)
			{
				if (Other && Other != Node)
				{
					Occupied.Add(Ops->GetNodeInfo(Other).Position);
				}
			}
			const FIntPoint Pos = LayeredLayout::PlaceCreatedNode(Deepest, DeepestWidth, Occupied);
			Node->Modify();
			Node->NodePosX = Pos.X;
			Node->NodePosY = Pos.Y;
		}
	}

	bool FBlueprintDslDomain::VerifyAfterMutation(UObject* Asset, const FString& /*Scope*/, FGraphDslError& OutError)
	{
		// Compile once after either mutation path.
		FBlueprintDslOps* Ops = GranularOps(Asset);
		if (!Ops)
		{
			return true;
		}
		const FBlueprintDslCompileResult Result = CompileKeepingEntryPositions(*Ops, Asset);
		if (!Result.bSuccess)
		{
			OutError = FGraphDslError::Make(ErrorCodes::CompileErrors, EGraphDslErrorKind::ApplyFailed, Result.Error);
			return false;
		}
		const FBpMutationScratch* Scratch = FindScratch(Asset);
		if (!Scratch || !Scratch->BeforeCompileErrors.IsSet())
		{
			// Without a baseline, compilation still runs but new errors cannot be isolated.
			return true;
		}
		/** An error line is '[Graph] "Title": message' (CompileBlueprint). Diff on the message
		 * alone: a write may legitimately retitle the graph or node a PRE-EXISTING error sits
		 * on, and that must not read as a new error. An error moving between same-message
		 * nodes therefore also reads as pre-existing - the safe direction. */
		auto ErrorKey = [](const FString& Line) -> FString
		{
			const int32 TitleStart = Line.Find(TEXT("] \""), ESearchCase::CaseSensitive);
			if (TitleStart == INDEX_NONE)
			{
				return Line;
			}
			const int32 Split = Line.Find(TEXT("\": "), ESearchCase::CaseSensitive, ESearchDir::FromStart, TitleStart + 3);
			return Split == INDEX_NONE ? Line : Line.Mid(Split + 3);
		};
		// Count-aware: duplicating an erroring node introduces a real new error instance.
		TMap<FString, int32> BaselineCounts;
		for (const FString& Before : Scratch->BeforeCompileErrors.GetValue())
		{
			++BaselineCounts.FindOrAdd(ErrorKey(Before));
		}
		TArray<FString> NewErrors;
		for (const FString& ErrorLine : Result.NodeErrors)
		{
			int32* Remaining = BaselineCounts.Find(ErrorKey(ErrorLine));
			if (Remaining != nullptr && *Remaining > 0)
			{
				--*Remaining;
			}
			else
			{
				NewErrors.Add(ErrorLine);
			}
		}
		if (!NewErrors.IsEmpty())
		{
			OutError = FGraphDslError::Make(ErrorCodes::CompileErrors, EGraphDslErrorKind::ApplyFailed,
				TEXT("The DSL you wrote introduced compile errors:"));
			for (const FString& ErrorLine : NewErrors)
			{
				OutError.Items.Add(FGraphDslErrorItem{ ErrorCodes::CompileErrors, ErrorLine });
			}
			return false;
		}
		return true;
	}

	bool FBlueprintDslDomain::GetNodeSchema(UObject* Asset, const FString& NodeType, FGraphDslNodeSchema& OutSchema, FGraphDslError& OutError) const
	{
		UBlueprint* Blueprint = RequireBlueprint(Asset, OutError);
		if (!Blueprint)
		{
			return false;
		}
		FBlueprintDslOps& Ops = NativeOps();
		// Any dialect-visible graph resolves the shared palette; the main page leads the list.
		const TArray<FBlueprintDslGraphInfo> Graphs = Ops.GetGraphInfos(Blueprint);
		if (Graphs.IsEmpty() || !Graphs[0].Graph)
		{
			OutError = FGraphDslError::Make(ErrorCodes::SchemaUnsupported, EGraphDslErrorKind::Internal, FString::Printf(
				TEXT("'%s' has no graphs to resolve node types against."), *Blueprint->GetPathName()));
			return false;
		}
		/** The pin probe creates and removes a template node, a net-zero mutation (the op restores
		 * the dirty flag). Its Modify events must not bump the change counter and stale sessions;
		 * everything the tracker sees inside this synchronous call is probe-caused. */
		TGuardValue<bool> SuppressTracking(bSuppressChangeTracking, true);
		const FBlueprintDslNodeInfoResult Result = Ops.GetNodeTypePins(Graphs[0].Graph, NodeType);
		if (!Result.bSuccess)
		{
			OutError = FGraphDslError::Make(ErrorCodes::UnknownNodeType, EGraphDslErrorKind::BadArgs, Result.Error);
			return false;
		}
		// A Blueprint node's schema is its pins; there is no separate property surface.
		OutSchema.SchemaDslText = NodeSchemaText(Result.NodeInfo);
		return true;
	}

	// Change tracking

	uint64 FBlueprintDslDomain::GetChangeCounter(UObject* Asset) const
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
		if (!Blueprint || bUnsubscribed)
		{
			return 0;
		}
		// Node edits may call Modify() without broadcasting Blueprint.OnChanged().
		if (!ObjectModifiedHandle.IsValid())
		{
			ObjectModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddRaw(
				const_cast<FBlueprintDslDomain*>(this), &FBlueprintDslDomain::OnAnyObjectModified);
		}
		return ChangeTracker.CounterFor(Blueprint);
	}

	void FBlueprintDslDomain::OnBlueprintEvent(UBlueprint* Blueprint) const
	{
		if (bSuppressChangeTracking)
		{
			return;
		}
		ChangeTracker.Bump(Blueprint);
	}

	void FBlueprintDslDomain::OnAnyObjectModified(UObject* Object) const
	{
		// Change tracking is game-thread-only; asynchronous loads do not invalidate sessions.
		if (Object == nullptr || !IsInGameThread() || bSuppressChangeTracking || ChangeTracker.IsEmpty())
		{
			return;
		}
		UBlueprint* Blueprint = Cast<UBlueprint>(Object);
		if (Blueprint == nullptr)
		{
			Blueprint = Object->GetTypedOuter<UBlueprint>();
		}
		ChangeTracker.Bump(Blueprint);
	}

	void FBlueprintDslDomain::UnsubscribeAll()
	{
		bUnsubscribed = true;
		ChangeTracker.UnsubscribeAll();
		if (ObjectModifiedHandle.IsValid())
		{
			FCoreUObjectDelegates::OnObjectModified.Remove(ObjectModifiedHandle);
			ObjectModifiedHandle.Reset();
		}
	}
}
