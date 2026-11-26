// Copyright Epic Games, Inc. All Rights Reserved.

#include "Scripting/ConversationEditingSubsystem.h"
#include "Scripting/ConversationNodeClipboard.h"

#include "AIGraphSchema.h"
#include "AIGraphTypes.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetScriptingUtils.h"
#include "ConversationChoiceNode.h"
#include "ConversationCompiler.h"
#include "ConversationDatabase.h"
#include "ConversationEntryPointNode.h"
#include "ConversationGraph.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphNode_Choice.h"
#include "ConversationGraphNode_EntryPoint.h"
#include "ConversationGraphNode_Knot.h"
#include "ConversationGraphNode_Requirement.h"
#include "ConversationGraphNode_SideEffect.h"
#include "ConversationGraphNode_Task.h"
#include "ConversationGraphUtils.h"
#include "ConversationGraphUtilsInternal.h"
#include "ConversationInstance.h"
#include "ConversationNode.h"
#include "ConversationRegistry.h"
#include "ConversationRequirementNode.h"
#include "ConversationSideEffectNode.h"
#include "ConversationSubNode.h"
#include "ConversationTaskNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Engine/Blueprint.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFeaturesSubsystem.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConversationEditingSubsystem)

#define LOCTEXT_NAMESPACE "ConversationEditingSubsystem"

namespace UE::ConversationGraph::Private
{
	void Raise(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(Message);
	}

	FString NodeLabel(const UEdGraphNode* Node)
	{
		if (const UAIGraphNode* AINode = Cast<UAIGraphNode>(Node))
		{
			if (AINode->NodeInstance)
			{
				return AINode->NodeInstance->GetClass()->GetName();
			}
		}
		return Node ? Node->GetClass()->GetName() : FString(TEXT("null"));
	}

	UConversationDatabase* GetDatabase(const UConversationGraph* Graph)
	{
		return Graph ? Cast<UConversationDatabase>(Graph->GetOuter()) : nullptr;
	}

	TArray<UConversationGraph*> GetConversationGraphs(const UConversationDatabase& Database)
	{
		TArray<UConversationGraph*> Result;
		for (UEdGraph* Graph : Database.GetSourceGraphs())
		{
			if (UConversationGraph* ConversationGraph = Cast<UConversationGraph>(Graph))
			{
				Result.Add(ConversationGraph);
			}
		}
		return Result;
	}

	bool CheckDatabase(const UConversationDatabase* Database)
	{
		if (!Database)
		{
			Raise(TEXT("Database is null."));
			return false;
		}
		return true;
	}

	/** Where a graph node lives: its graph, the graph's database, and the task holding it when it is a subnode. */
	struct FNodeContext
	{
		UConversationGraph* Graph = nullptr;
		UConversationDatabase* Database = nullptr;
		UConversationGraphNode* Owner = nullptr;
	};

	UConversationGraphNode* FindSubNodeOwner(const UConversationGraph& Graph, const UAIGraphNode& SubNode)
	{
		UConversationGraphNode* Parent = Cast<UConversationGraphNode>(SubNode.ParentNode);
		if (Parent && Parent->SubNodes.Contains(&SubNode))
		{
			return Parent;
		}
		// ParentNode is transient, repaired only by a compile and left dangling by a detach; the owner's list is the truth
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			UConversationGraphNode* Candidate = Cast<UConversationGraphNode>(Node);
			if (Candidate && Candidate->SubNodes.Contains(&SubNode))
			{
				return Candidate;
			}
		}
		return nullptr;
	}

	// Raises when Node is null, not outered to a Conversation graph of a database, or no longer listed by that graph
	// (a removed node keeps its outer).
	bool ResolveNode(const UEdGraphNode* Node, const TCHAR* Role, FNodeContext& OutContext)
	{
		if (!Node)
		{
			Raise(FString::Printf(TEXT("%s is null."), Role));
			return false;
		}
		OutContext.Graph = Cast<UConversationGraph>(Node->GetOuter());
		OutContext.Database = GetDatabase(OutContext.Graph);
		if (!OutContext.Database)
		{
			Raise(FString::Printf(TEXT("%s (%s) is not part of a Conversation Database graph."), Role, *NodeLabel(Node)));
			return false;
		}
		const UAIGraphNode* AINode = Cast<UAIGraphNode>(Node);
		if (AINode && AINode->IsSubNode())
		{
			OutContext.Owner = FindSubNodeOwner(*OutContext.Graph, *AINode);
			if (!OutContext.Owner || !OutContext.Graph->Nodes.Contains(OutContext.Owner))
			{
				Raise(FString::Printf(TEXT("%s (%s) is a subnode no task of its graph holds; the handle is stale."), Role, *NodeLabel(Node)));
				return false;
			}
		}
		else if (!OutContext.Graph->Nodes.Contains(Node))
		{
			Raise(FString::Printf(TEXT("%s (%s) was removed from its graph; the handle is stale."), Role, *NodeLabel(Node)));
			return false;
		}
		return true;
	}

	// Whether the user could edit the asset in the content browser; a database in the transient package, such as one a
	// script builds, has no such policy. Raises on refusal.
	bool CheckWritable(const UConversationDatabase& Database)
	{
		if (Database.GetOutermost() == GetTransientPackage())
		{
			return true;
		}
		switch (AssetScriptingUtils::GetAssetAccess(Database, /*bRequireWritable*/ true))
		{
		case AssetScriptingUtils::EAssetAccess::Allowed:
			return true;
		case AssetScriptingUtils::EAssetAccess::ReadOnly:
			Raise(FString::Printf(TEXT("%s is read-only in this editor and cannot be edited.")
				, *AssetScriptingUtils::ConvertToVirtualPath(Database)));
			return false;
		case AssetScriptingUtils::EAssetAccess::PathNotAllowed:
			Raise(FString::Printf(TEXT("%s is on a path this project does not allow editing.")
				, *AssetScriptingUtils::ConvertToVirtualPath(Database)));
			return false;
		default:
			Raise(FString::Printf(TEXT("%s is hidden in this editor and cannot be edited."), *AssetScriptingUtils::ConvertToVirtualPath(Database)));
			return false;
		}
	}

	// The Conversation editor refuses property edits while PIE runs (FConversationEditor::IsPropertyEditable); so does every
	// scripted edit. A null GEditor (commandlet) means no PIE.
	bool CheckNotInPIE()
	{
		if (GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor))
		{
			Raise(TEXT("Cannot edit a Conversation Database while PIE is running."));
			return false;
		}
		return true;
	}

	bool CheckEditable(const UConversationDatabase& Database)
	{
		return CheckWritable(Database) && CheckNotInPIE();
	}

	// A half-gathered registry would yield a confident partial list; the PIE-begin scan has no caller to tell and is left alone.
	bool CheckRegistryReady()
	{
		if (IAssetRegistry::GetChecked().IsGathering())
		{
			Raise(TEXT("The asset registry is still scanning assets; retry when it has finished."));
			return false;
		}
		return true;
	}

	TArray<FAssetData> GatherOutOfDateDatabaseAssets()
	{
		TArray<FAssetData> Visible;
		UE::ConversationGraph::ForEachVisibleDatabaseAsset([&Visible](const FAssetData& Asset) { Visible.Add(Asset); });
		return UE::ConversationGraph::FilterOutOfDate(Visible);
	}

	void FinishEdit(UConversationDatabase& Database)
	{
		for (UConversationGraph* Graph : GetConversationGraphs(Database))
		{
			Graph->NotifyGraphChanged();
		}
		Database.PostEditChange();
		Database.MarkPackageDirty();
	}

	void ForEachGraphNode(const UConversationDatabase& Database, bool bIncludeSubNodes, TFunctionRef<void(UConversationGraphNode&)> Visitor)
	{
		for (const UConversationGraph* Graph : GetConversationGraphs(Database))
		{
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(Node);
				if (!GraphNode)
				{
					continue;
				}
				Visitor(*GraphNode);
				if (!bIncludeSubNodes)
				{
					continue;
				}
				for (UAIGraphNode* SubNode : GraphNode->SubNodes)
				{
					if (UConversationGraphNode* ConversationSubNode = Cast<UConversationGraphNode>(SubNode))
					{
						Visitor(*ConversationSubNode);
					}
				}
			}
		}
	}
	// Records everything a compile rewrites (every node's error text, every instance's connections, subnode list and
	// compiled GUID), so an undo restores the compiled state along with the edit.
	void ModifyForCompile(UConversationDatabase& Database)
	{
		Database.PreEditChange(nullptr);
		Database.Modify();
		for (UConversationGraph* Graph : GetConversationGraphs(Database))
		{
			Graph->Modify();
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				Node->Modify();
			}
		}
		ForEachGraphNode(Database, /*bIncludeSubNodes*/ true, [](UConversationGraphNode& Node)
		{
			if (Node.IsSubNode())
			{
				Node.Modify();
			}
			if (Node.NodeInstance)
			{
				Node.NodeInstance->Modify();
			}
		});
	}
}

namespace ConversationEditingPrivate = UE::ConversationGraph::Private;

TArray<UConversationGraph*> UConversationEditingSubsystem::GetGraphs(UConversationDatabase* Database)
{
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return {};
	}
	return ConversationEditingPrivate::GetConversationGraphs(*Database);
}

UConversationGraph* UConversationEditingSubsystem::EnsureDefaultGraph(UConversationDatabase* Database)
{
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return nullptr;
	}
	if (!Database->GetSourceGraphs().IsEmpty())
	{
		UEdGraph* First = Database->GetSourceGraphs()[0];
		if (!First)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s's first graph failed to load; reload the asset."), *Database->GetName()));
			return nullptr;
		}
		return CastChecked<UConversationGraph>(First);
	}
	if (!ConversationEditingPrivate::CheckEditable(*Database))
	{
		return nullptr;
	}

	// what FConversationEditor::RestoreConversation runs for an asset that has no graph yet
	const FScopedTransaction Transaction(LOCTEXT("EnsureDefaultGraph", "Create Conversation Graph"));
	Database->PreEditChange(nullptr);
	Database->Modify();
	UConversationGraph* Graph = FConversationCompiler::AddNewGraph(Database, TEXT("ConversationGraph"));
	Graph->OnLoaded();
	Graph->Initialize();
	Graph->UpdateAsset(/*UpdateFlags*/ 0);
	ConversationEditingPrivate::FinishEdit(*Database);
	return Graph;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::GetGraphNodes(UConversationDatabase* Database, bool bIncludeSubNodes)
{
	TArray<UConversationGraphNode*> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	ConversationEditingPrivate::ForEachGraphNode(*Database, bIncludeSubNodes, [&Result](UConversationGraphNode& Node) { Result.Add(&Node); });
	return Result;
}

TArray<UConversationGraphNode_Knot*> UConversationEditingSubsystem::GetRerouteNodes(UConversationDatabase* Database)
{
	TArray<UConversationGraphNode_Knot*> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	for (const UConversationGraph* Graph : ConversationEditingPrivate::GetConversationGraphs(*Database))
	{
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(Node))
			{
				Result.Add(Knot);
			}
		}
	}
	return Result;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::GetUnreachableGraphNodes(UConversationDatabase* Database)
{
	TArray<UConversationGraphNode*> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ false, [&Result, Database](UConversationGraphNode& Node)
	{
		if (!Database->IsNodeReachable(Node.NodeGuid))
		{
			Result.Add(&Node);
		}
	});
	return Result;
}

bool UConversationEditingSubsystem::IsNodeReachable(UConversationGraphNode* GraphNode)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(GraphNode, TEXT("GraphNode"), Context))
	{
		return false;
	}
	const UConversationGraphNode* TopLevelNode = Context.Owner ? Context.Owner : GraphNode;
	return Context.Database->IsNodeReachable(TopLevelNode->NodeGuid);
}

UConversationNode* UConversationEditingSubsystem::GetNodeInstance(UConversationGraphNode* GraphNode)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(GraphNode, TEXT("GraphNode"), Context))
	{
		return nullptr;
	}
	UConversationNode* Instance = Cast<UConversationNode>(GraphNode->NodeInstance);
	if (!Instance)
	{
		ConversationEditingPrivate::Raise(FString::Printf(
			TEXT("%s has no node instance: its class %s is missing or not loaded (the editor shows it as Unknown Node).")
			, *GraphNode->GetName(), *GraphNode->ClassData.GetClassName()));
		return nullptr;
	}
	return Instance;
}

UConversationGraphNode* UConversationEditingSubsystem::GetGraphNode(UConversationNode* NodeInstance)
{
	if (!NodeInstance)
	{
		ConversationEditingPrivate::Raise(TEXT("NodeInstance is null."));
		return nullptr;
	}
	const UConversationDatabase* Database = NodeInstance->GetTypedOuter<UConversationDatabase>();
	if (!Database)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a node of a Conversation Database.")
			, *AssetScriptingUtils::ConvertToVirtualPathsInText(NodeInstance->GetPathName())));
		return nullptr;
	}
	UConversationGraphNode* Found = nullptr;
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ true, [&Found, NodeInstance](UConversationGraphNode& Node)
	{
		if (!Found && Node.NodeInstance == NodeInstance)
		{
			Found = &Node;
		}
	});
	if (!Found)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("No graph node of %s wraps %s; the instance was left behind by a deleted node.")
			, *Database->GetName(), *NodeInstance->GetName()));
		return nullptr;
	}
	return Found;
}

UConversationGraphNode* UConversationEditingSubsystem::FindGraphNodeByGuid(UConversationDatabase* Database, FGuid NodeGuid)
{
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return nullptr;
	}
	UConversationGraphNode* Found = nullptr;
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ true, [&Found, &NodeGuid](UConversationGraphNode& Node)
	{
		if (!Found && Node.NodeGuid == NodeGuid)
		{
			Found = &Node;
		}
	});
	if (!Found)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s has no node with GUID %s."), *Database->GetName(), *NodeGuid.ToString()));
		return nullptr;
	}
	return Found;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::GetOutgoingGraphNodes(UEdGraphNode* Node)
{
	TArray<UConversationGraphNode*> Result;
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Node"), Context))
	{
		return Result;
	}
	const auto Collect = [&Result](UConversationGraphNode* Linked) { Result.Add(Linked); };
	if (const UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(Node))
	{
		UE::ConversationGraph::ForEachOutgoingConversationNode(*Knot->GetOutputPin(), Collect);
		return Result;
	}
	const UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(Node);
	if (!GraphNode)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is neither a Conversation node nor a reroute node.")
			, *ConversationEditingPrivate::NodeLabel(Node)));
		return Result;
	}
	UEdGraphPin* OutputPin = Context.Owner ? nullptr : GraphNode->GetOutputPin();
	if (!OutputPin)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s has no output pin: subnodes carry no links; ask their task.")
			, *ConversationEditingPrivate::NodeLabel(Node)));
		return Result;
	}
	UE::ConversationGraph::ForEachOutgoingConversationNodeSorted(*OutputPin, Collect);
	return Result;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::GetIncomingGraphNodes(UEdGraphNode* Node)
{
	TArray<UConversationGraphNode*> Result;
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Node"), Context))
	{
		return Result;
	}
	UEdGraphPin* InputPin = nullptr;
	if (const UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(Node))
	{
		InputPin = Knot->GetInputPin();
	}
	else if (const UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(Node))
	{
		if (Context.Owner)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s has no input pin: subnodes carry no links; ask their task.")
				, *ConversationEditingPrivate::NodeLabel(Node)));
			return Result;
		}
		InputPin = GraphNode->GetInputPin();
	}
	else
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is neither a Conversation node nor a reroute node.")
			, *ConversationEditingPrivate::NodeLabel(Node)));
		return Result;
	}
	if (!InputPin)
	{
		// an entry point: nothing leads to it
		return Result;
	}
	UE::ConversationGraph::ForEachIncomingConversationNode(*InputPin, [&Result](UConversationGraphNode* Linked) { Result.Add(Linked); });
	return Result;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::GetSubNodes(UConversationGraphNode* TaskNode)
{
	TArray<UConversationGraphNode*> Result;
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(TaskNode, TEXT("TaskNode"), Context))
	{
		return Result;
	}
	if (Context.Owner)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is a subnode of %s and holds no subnodes of its own.")
			, *ConversationEditingPrivate::NodeLabel(TaskNode), *ConversationEditingPrivate::NodeLabel(Context.Owner)));
		return Result;
	}
	for (UAIGraphNode* SubNode : TaskNode->SubNodes)
	{
		if (UConversationGraphNode* ConversationSubNode = Cast<UConversationGraphNode>(SubNode))
		{
			Result.Add(ConversationSubNode);
		}
	}
	return Result;
}

TArray<UConversationGraphNode*> UConversationEditingSubsystem::FindGraphNodes(UConversationDatabase* Database, const FString& SearchText)
{
	TArray<UConversationGraphNode*> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	const TArray<FString> Tokens = UE::ConversationGraph::TokenizeSearchText(SearchText);
	if (Tokens.IsEmpty())
	{
		return Result;
	}
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ true, [&Result, &Tokens](UConversationGraphNode& Node)
	{
		if (UE::ConversationGraph::MatchesSearchTokens(Tokens, UE::ConversationGraph::GetSearchString(Node)))
		{
			Result.Add(&Node);
		}
	});
	return Result;
}

void UConversationEditingSubsystem::RecompileDatabase(UConversationDatabase* Database)
{
	if (!ConversationEditingPrivate::CheckDatabase(Database) || !ConversationEditingPrivate::CheckEditable(*Database))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RecompileDatabase", "Recompile Conversation Database"));
	ConversationEditingPrivate::ModifyForCompile(*Database);
	UE::ConversationGraph::RecompileFromSourceGraphs(*Database);
	ConversationEditingPrivate::FinishEdit(*Database);
}

int32 UConversationEditingSubsystem::GetCompilerVersion()
{
	return FConversationCompiler::GetCompilerVersion();
}

bool UConversationEditingSubsystem::IsCompiledDataOutOfDate(UConversationDatabase* Database)
{
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return false;
	}
	return FConversationCompiler::GetCompiledVersion(*Database) < FConversationCompiler::GetCompilerVersion();
}

TArray<FString> UConversationEditingSubsystem::FindOutOfDateDatabases()
{
	TArray<FString> Result;
	if (!ConversationEditingPrivate::CheckRegistryReady())
	{
		return Result;
	}
	for (const FAssetData& Asset : ConversationEditingPrivate::GatherOutOfDateDatabaseAssets())
	{
		Result.Add(AssetScriptingUtils::ConvertToVirtualPath(Asset.GetObjectPathString()));
	}
	return Result;
}

TArray<UConversationDatabase*> UConversationEditingSubsystem::RecompileOutOfDateDatabases()
{
	TArray<UConversationDatabase*> Result;
	if (!ConversationEditingPrivate::CheckRegistryReady() || !ConversationEditingPrivate::CheckNotInPIE())
	{
		return Result;
	}
	const TArray<FAssetData> OutOfDate = ConversationEditingPrivate::GatherOutOfDateDatabaseAssets();
	if (OutOfDate.IsEmpty())
	{
		return Result;
	}

	const FScopedTransaction Transaction(LOCTEXT("RecompileOutOfDateDatabases", "Recompile Out-of-date Conversation Databases"));
	TArray<FString> Failures;
	for (const FAssetData& Asset : OutOfDate)
	{
		const FString VirtualPath = AssetScriptingUtils::ConvertToVirtualPath(Asset.GetObjectPathString());
		// decided from the registry entry, before anything is loaded; the gather already dropped hidden and disallowed assets
		if (AssetScriptingUtils::GetAssetAccess(Asset.GetSoftObjectPath(), /*bRequireWritable*/ true) != AssetScriptingUtils::EAssetAccess::Allowed)
		{
			Failures.Add(FString::Printf(TEXT("%s is read-only"), *VirtualPath));
			continue;
		}
		UConversationDatabase* Database = Cast<UConversationDatabase>(Asset.GetAsset());
		if (!Database)
		{
			Failures.Add(FString::Printf(TEXT("%s failed to load"), *VirtualPath));
			continue;
		}
		RecompileDatabase(Database);
		Result.Add(Database);
	}
	if (!Failures.IsEmpty())
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%d database(s) recompiled; not recompiled: %s."), Result.Num()
			, *FString::Join(Failures, TEXT("; "))));
	}
	return Result;
}

TArray<FConversationCompileMessage> UConversationEditingSubsystem::GetCompileMessages(UConversationDatabase* Database)
{
	TArray<FConversationCompileMessage> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ true, [&Result](UConversationGraphNode& Node)
	{
		for (const FString& Message : { Node.ErrorMsg, Node.ErrorMessage })
		{
			if (!Message.IsEmpty())
			{
				FConversationCompileMessage& Entry = Result.AddDefaulted_GetRef();
				Entry.GraphNode = &Node;
				Entry.Message = Message;
			}
		}
	});
	return Result;
}

// ------------------------------------------------------------------ //
// Authoring
// ------------------------------------------------------------------ //

namespace UE::ConversationGraph::Private
{
	constexpr const TCHAR* GeneratedClassSuffix = TEXT("_C");

	/** The Blueprint asset a generated class comes from: the class name minus its suffix, in its package. */
	FSoftObjectPath MakeBlueprintAssetPath(const FString& PackageName, const FString& ClassName)
	{
		const FString AssetName = ClassName.EndsWith(GeneratedClassSuffix) ? ClassName.LeftChop(FCString::Strlen(GeneratedClassSuffix)) : ClassName;
		return FSoftObjectPath(PackageName + TEXT(".") + AssetName);
	}

	bool IsVisibleBlueprint(const FString& PackageName, const FString& ClassName)
	{
		return AssetScriptingUtils::GetAssetAccess(MakeBlueprintAssetPath(PackageName, ClassName), /*bRequireWritable*/ false)
			== AssetScriptingUtils::EAssetAccess::Allowed;
	}

	/**
	 * Whether the add menus offer the class, and for a Blueprint whether the user can see its asset; a loaded class is
	 * matched by name and package, so no Blueprint package is loaded for the answer.
	 */
	bool IsPlaceable(const UClass& NodeClass)
	{
		const TArray<FGraphNodeClassData> Placeable = UE::ConversationGraph::GatherPlaceableNodeClasses(UConversationNode::StaticClass());
		const FString ClassName = NodeClass.GetName();
		const FString PackageName = NodeClass.GetPackage()->GetName();
		for (const FGraphNodeClassData& Data : Placeable)
		{
			if (Data.GetClassName() != ClassName)
			{
				continue;
			}
			// the cache lists classes by name, so a same-named class in another package is another entry
			if (Data.IsBlueprint())
			{
				if (Data.GetPackageName() == PackageName)
				{
					return IsVisibleBlueprint(PackageName, ClassName);
				}
			}
			else if (!NodeClass.HasAnyClassFlags(CLASS_CompiledFromBlueprint))
			{
				return true;
			}
		}
		return false;
	}

	// The class cache lists Blueprint classes from the asset registry; while it gathers, a Blueprint class may be missing.
	bool CheckBlueprintClassListable(const UClass* NodeClass)
	{
		return !NodeClass || !NodeClass->HasAnyClassFlags(CLASS_CompiledFromBlueprint) || CheckRegistryReady();
	}

	bool CheckPlaceable(const UClass* NodeClass, const UClass& RequiredBase)
	{
		if (!CheckBlueprintClassListable(NodeClass))
		{
			return false;
		}
		if (!NodeClass || !NodeClass->IsChildOf(&RequiredBase) || !IsPlaceable(*NodeClass))
		{
			Raise(FString::Printf(
				TEXT("%s is not a placeable %s: pass a concrete, non-deprecated subclass the editor's add menu offers (see IsPlaceableNodeClass).")
				, *GetNameSafe(NodeClass), *RequiredBase.GetName()));
			return false;
		}
		return true;
	}

	// Raises when Graph is null or not a graph of a Conversation Database.
	bool ResolveGraph(UConversationGraph* Graph, const TCHAR* Role, UConversationDatabase*& OutDatabase)
	{
		OutDatabase = GetDatabase(Graph);
		if (!Graph)
		{
			Raise(FString::Printf(TEXT("%s is null."), Role));
			return false;
		}
		if (!OutDatabase)
		{
			Raise(FString::Printf(TEXT("%s (%s) is not a graph of a Conversation Database."), Role, *Graph->GetName()));
			return false;
		}
		return true;
	}

	/** The graph node class the schema pairs with a subnode class: requirement, side effect or choice; null for another kind. */
	UClass* GraphNodeClassForSubNode(const UClass& SubNodeClass)
	{
		if (SubNodeClass.IsChildOf(UConversationRequirementNode::StaticClass()))
		{
			return UConversationGraphNode_Requirement::StaticClass();
		}
		if (SubNodeClass.IsChildOf(UConversationSideEffectNode::StaticClass()))
		{
			return UConversationGraphNode_SideEffect::StaticClass();
		}
		if (SubNodeClass.IsChildOf(UConversationChoiceNode::StaticClass()))
		{
			return UConversationGraphNode_Choice::StaticClass();
		}
		return nullptr;
	}

	/** A top-level node placed by the add menu's action, run on a template as the menu runs it; the instance is created with it. */
	UConversationGraphNode* CreateGraphNode(UConversationGraph& Graph, UClass* GraphNodeClass, UClass* InstanceClass, const FVector2D& Position)
	{
		UConversationGraphNode* Template = NewObject<UConversationGraphNode>(GetTransientPackage(), GraphNodeClass);
		// as the class cache describes the class: a Blueprint entry keeps its package, so a reload can find the class again
		UAIGraphNode::UpdateNodeClassDataFrom(InstanceClass, Template->ClassData);
		FAISchemaAction_NewNode Action;
		Action.NodeTemplate = Template;
		const FVector2f Location(static_cast<float>(Position.X), static_cast<float>(Position.Y));
		return CastChecked<UConversationGraphNode>(Action.PerformAction(&Graph, /*FromPin*/ nullptr, Location, /*bSelectNewNode*/ false));
	}

	// Graph units are stored as int32; a script may pass anything a double holds.
	bool CheckPosition(const FVector2D& Position)
	{
		constexpr double Limit = 1.0e8;
		if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || FMath::Abs(Position.X) > Limit || FMath::Abs(Position.Y) > Limit)
		{
			Raise(FString::Printf(TEXT("Position (%s) must be finite graph units within +/-%.0f."), *Position.ToString(), Limit));
			return false;
		}
		return true;
	}

	// Subnodes carry no pins and an entry point has no input; null then, the caller raises.
	UEdGraphPin* GetOutputPinOf(UEdGraphNode& Node, const FNodeContext& Context)
	{
		if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(&Node))
		{
			return Knot->GetOutputPin();
		}
		UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(&Node);
		return GraphNode && !Context.Owner ? GraphNode->GetOutputPin() : nullptr;
	}

	UEdGraphPin* GetInputPinOf(UEdGraphNode& Node, const FNodeContext& Context)
	{
		if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(&Node))
		{
			return Knot->GetInputPin();
		}
		UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(&Node);
		return GraphNode && !Context.Owner ? GraphNode->GetInputPin() : nullptr;
	}

	FString DescribePinless(const UEdGraphNode& Node, const FNodeContext& Context, const TCHAR* PinKind)
	{
		if (Context.Owner)
		{
			return FString::Printf(TEXT("%s is a subnode of %s and has no %s pin; subnodes carry no links.")
				, *NodeLabel(&Node), *NodeLabel(Context.Owner), PinKind);
		}
		if (Node.IsA<UConversationGraphNode_EntryPoint>())
		{
			return FString::Printf(TEXT("%s is an entry point and has no %s pin."), *NodeLabel(&Node), PinKind);
		}
		return FString::Printf(TEXT("%s is neither a Conversation node nor a reroute node and has no %s pin."), *NodeLabel(&Node), PinKind);
	}

	/** Both ends of a prospective link, resolved and checked to share one graph, with From's output and To's input pins. */
	struct FLinkEnds
	{
		FNodeContext From;
		FNodeContext To;
		UEdGraphPin* Out = nullptr;
		UEdGraphPin* In = nullptr;
	};

	bool ResolveLinkEnds(UEdGraphNode* From, UEdGraphNode* To, FLinkEnds& OutEnds)
	{
		if (!ResolveNode(From, TEXT("From"), OutEnds.From) || !ResolveNode(To, TEXT("To"), OutEnds.To))
		{
			return false;
		}
		if (OutEnds.From.Graph != OutEnds.To.Graph)
		{
			Raise(FString::Printf(TEXT("%s and %s are in different graphs; links join nodes of one graph."), *NodeLabel(From), *NodeLabel(To)));
			return false;
		}
		OutEnds.Out = GetOutputPinOf(*From, OutEnds.From);
		if (!OutEnds.Out)
		{
			Raise(DescribePinless(*From, OutEnds.From, TEXT("output")));
			return false;
		}
		OutEnds.In = GetInputPinOf(*To, OutEnds.To);
		if (!OutEnds.In)
		{
			Raise(DescribePinless(*To, OutEnds.To, TEXT("input")));
			return false;
		}
		return true;
	}

	/**
	 * Whether Target is reachable from Start through output links, reroute nodes included.
	 * With Within, the walk past Start enters only nodes in it; without, every link is followed.
	 */
	bool ReachesThroughOutputs(const UEdGraphNode& Start, const UEdGraphNode& Target, const TSet<UEdGraphNode*>* Within = nullptr)
	{
		TSet<const UEdGraphNode*> Visited;
		TArray<const UEdGraphNode*> Pending({ &Start });
		while (!Pending.IsEmpty())
		{
			const UEdGraphNode* Node = Pending.Pop(EAllowShrinking::No);
			if (Node == &Target)
			{
				return true;
			}
			bool bAlreadyVisited = false;
			Visited.Add(Node, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin || Pin->Direction != EGPD_Output)
				{
					continue;
				}
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					UEdGraphNode* Next = Linked ? Linked->GetOwningNode() : nullptr;
					if (Next && (!Within || Within->Contains(Next)))
					{
						Pending.Add(Next);
					}
				}
			}
		}
		return false;
	}

	// The editor's wire rules plus the subsystem's own cycle check: the schema's follows the first input link only and sits
	// behind a cvar, so a script gets the editor's no-cycle rule over every link, whatever the cvar says.
	FConversationConnectionCheck CheckConnection(const FLinkEnds& Ends)
	{
		FConversationConnectionCheck Result;
		UEdGraphNode* From = Ends.Out->GetOwningNode();
		UEdGraphNode* To = Ends.In->GetOwningNode();
		if (Ends.Out->LinkedTo.Contains(Ends.In))
		{
			Result.Reason = FString::Printf(TEXT("%s is already linked to %s."), *NodeLabel(From), *NodeLabel(To));
			return Result;
		}
		if (From == To || ReachesThroughOutputs(*To, *From))
		{
			Result.Reason = FString::Printf(TEXT("Linking %s to %s would create a cycle through %s.")
				, *NodeLabel(From), *NodeLabel(To), *NodeLabel(To));
			return Result;
		}
		const FPinConnectionResponse Response = Ends.From.Graph->GetSchema()->CanCreateConnection(Ends.Out, Ends.In);
		switch (Response.Response)
		{
		case CONNECT_RESPONSE_MAKE:
			Result.bAllowed = true;
			break;
		case CONNECT_RESPONSE_DISALLOW:
			Result.Reason = Response.Message.ToString();
			break;
		case CONNECT_RESPONSE_BREAK_OTHERS_A:
		case CONNECT_RESPONSE_BREAK_OTHERS_B:
		case CONNECT_RESPONSE_BREAK_OTHERS_AB:
		{
			// the schema answers "replace" for a reroute output pin whether or not it holds a link
			const bool bBreaksOut = Response.Response != CONNECT_RESPONSE_BREAK_OTHERS_B && !Ends.Out->LinkedTo.IsEmpty();
			const bool bBreaksIn = Response.Response != CONNECT_RESPONSE_BREAK_OTHERS_A && !Ends.In->LinkedTo.IsEmpty();
			if (!bBreaksOut && !bBreaksIn)
			{
				Result.bAllowed = true;
				break;
			}
			Result.bReplacesExisting = true;
			Result.Reason = FString::Printf(TEXT("%s; the link would replace an existing one. Disconnect it first."), *Response.Message.ToString());
			break;
		}
		default:
			Result.bReplacesExisting = true;
			Result.Reason = FString::Printf(TEXT("%s; the link would replace an existing one. Disconnect it first."), *Response.Message.ToString());
			break;
		}
		return Result;
	}

	void ModifyLinkEnds(const FLinkEnds& Ends)
	{
		ModifyForCompile(*Ends.From.Database);
		Ends.Out->GetOwningNode()->Modify();
		Ends.In->GetOwningNode()->Modify();
	}

	void CompileAndFinishEdit(UConversationGraph& Graph)
	{
		Graph.UpdateAsset(/*UpdateFlags*/ 0);
		FinishEdit(*GetDatabase(&Graph));
	}

	/** Inserts at Index, clamped to the list; -1 appends. */
	int32 ClampInsertIndex(int32 Index, int32 Num)
	{
		return Index < 0 || Index > Num ? Num : Index;
	}

	/**
	 * The transaction of an edit that may still be refused after it has changed the graph. Abort removes what the edit
	 * created and ends the database's edit-change scope; it cancels the transaction only when this call opened it,
	 * because UTransBuffer::Cancel from inside a caller's transaction cancels the caller's too, and canceling reverts
	 * nothing (the record is dropped), so the removal is explicit either way.
	 */
	class FRefusableEdit final
	{
	public:
		explicit FRefusableEdit(const FText& Description)
			: bOwnsTransaction(!GEditor || !GEditor->IsTransactionActive())
			, Transaction(Description)
		{
		}

		void Abort(UConversationDatabase& Database, const TSet<UEdGraphNode*>& CreatedNodes)
		{
			for (UEdGraphNode* Node : CreatedNodes)
			{
				if (Node)
				{
					Node->DestroyNode();
				}
			}
			Database.PostEditChange();
			if (bOwnsTransaction)
			{
				Transaction.Cancel();
			}
		}

	private:
		const bool bOwnsTransaction;
		FScopedTransaction Transaction;
	};
}

TArray<FConversationNodeClassInfo> UConversationEditingSubsystem::GetPlaceableNodeClasses(TSubclassOf<UConversationNode> BaseClass)
{
	if (!*BaseClass)
	{
		ConversationEditingPrivate::Raise(TEXT("BaseClass is null; pass ConversationNode or one of its subclasses."));
		return {};
	}
	if (!ConversationEditingPrivate::CheckRegistryReady())
	{
		return {};
	}
	TArray<FGraphNodeClassData> Placeable = UE::ConversationGraph::GatherPlaceableNodeClasses(*BaseClass);

	TArray<FConversationNodeClassInfo> Result;
	Result.Reserve(Placeable.Num());
	for (FGraphNodeClassData& Data : Placeable)
	{
		FConversationNodeClassInfo Info;
		Info.ClassName = Data.GetClassName();
		Info.DisplayName = Data.ToString();
		Info.Category = Data.GetCategory();
		Info.bIsBlueprint = Data.IsBlueprint();
		if (Info.bIsBlueprint)
		{
			const FString PackageName = Data.GetPackageName();
			if (!ConversationEditingPrivate::IsVisibleBlueprint(PackageName, Info.ClassName))
			{
				continue;
			}
			Info.GeneratedClassPackage = AssetScriptingUtils::ConvertToVirtualPath(PackageName);
			// a loaded generated class is found by path; an unloaded one stays null rather than loading the package here
			Info.LoadedClass = FindObject<UClass>(nullptr, *(PackageName + TEXT(".") + Info.ClassName));
		}
		else
		{
			Info.LoadedClass = Data.GetClass();
		}
		Result.Add(MoveTemp(Info));
	}
	return Result;
}

UClass* UConversationEditingSubsystem::LoadNodeClass(const FConversationNodeClassInfo& Info)
{
	UClass* LoadedClass = Info.LoadedClass;
	if (!Info.bIsBlueprint)
	{
		if (!LoadedClass)
		{
			LoadedClass = FindFirstObject<UClass>(*Info.ClassName, EFindFirstObjectOptions::NativeFirst);
		}
		if (!LoadedClass || !LoadedClass->HasAnyClassFlags(CLASS_Native))
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("No native class named %s is loaded."), *Info.ClassName));
			return nullptr;
		}
	}
	else
	{
		FString PackageName;
		if (!AssetScriptingUtils::TryConvertToInternalPath(Info.GeneratedClassPackage, PackageName))
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a content path the content browser knows.")
				, *Info.GeneratedClassPackage));
			return nullptr;
		}
		// checked again for a class already loaded, since the folder may have been hidden after the listing
		if (!ConversationEditingPrivate::IsVisibleBlueprint(PackageName, Info.ClassName))
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is hidden from the user or not allowed; it cannot be loaded from script.")
				, *Info.GeneratedClassPackage));
			return nullptr;
		}
		if (!LoadedClass)
		{
			if (!ConversationEditingPrivate::CheckRegistryReady())
			{
				return nullptr;
			}
			// only a registered Blueprint asset is loaded on a script's say-so, not any visible package
			const FAssetData BlueprintAsset =
				IAssetRegistry::GetChecked().GetAssetByObjectPath(ConversationEditingPrivate::MakeBlueprintAssetPath(PackageName, Info.ClassName));
			if (!BlueprintAsset.IsValid() || !BlueprintAsset.IsInstanceOf(UBlueprint::StaticClass()))
			{
				ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s holds no Blueprint asset for class %s.")
					, *Info.GeneratedClassPackage, *Info.ClassName));
				return nullptr;
			}
			UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_NoRedirects);
			if (!Package)
			{
				ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s failed to load."), *Info.GeneratedClassPackage));
				return nullptr;
			}
			Package->FullyLoad();
			LoadedClass = FindObject<UClass>(Package, *Info.ClassName);
			if (!LoadedClass)
			{
				ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s holds no class named %s."), *Info.GeneratedClassPackage, *Info.ClassName));
				return nullptr;
			}
		}
	}
	if (!LoadedClass->IsChildOf(UConversationNode::StaticClass()))
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a Conversation node class."), *Info.ClassName));
		return nullptr;
	}
	return LoadedClass;
}

bool UConversationEditingSubsystem::IsPlaceableNodeClass(TSubclassOf<UConversationNode> NodeClass)
{
	if (!ConversationEditingPrivate::CheckBlueprintClassListable(*NodeClass))
	{
		return false;
	}
	return *NodeClass && ConversationEditingPrivate::IsPlaceable(**NodeClass);
}

UConversationGraphNode* UConversationEditingSubsystem::AddEntryPoint(
	UConversationGraph* Graph, FGameplayTag EntryTag, FVector2D Position, TSubclassOf<UConversationEntryPointNode> EntryPointClass)
{
	UConversationDatabase* Database = nullptr;
	UClass* InstanceClass = *EntryPointClass ? *EntryPointClass : UConversationEntryPointNode::StaticClass();
	if (!ConversationEditingPrivate::ResolveGraph(Graph, TEXT("Graph"), Database)
		|| !ConversationEditingPrivate::CheckPlaceable(InstanceClass, *UConversationEntryPointNode::StaticClass())
		|| !ConversationEditingPrivate::CheckPosition(Position) || !ConversationEditingPrivate::CheckEditable(*Database))
	{
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddEntryPoint", "Add Conversation Entry Point"));
	ConversationEditingPrivate::ModifyForCompile(*Database);
	UConversationGraphNode* Node = ConversationEditingPrivate::CreateGraphNode(*Graph, UConversationGraphNode_EntryPoint::StaticClass(), InstanceClass
		, Position);
	if (UConversationEntryPointNode* Instance = Node->GetRuntimeNode<UConversationEntryPointNode>())
	{
		FProperty* TagProperty = FindFProperty<FProperty>(
			UConversationEntryPointNode::StaticClass(), GET_MEMBER_NAME_CHECKED(UConversationEntryPointNode, EntryTag));
		Instance->PreEditChange(TagProperty);
		Instance->Modify();
		Instance->EntryTag = EntryTag;
		FPropertyChangedEvent ChangedEvent(TagProperty, EPropertyChangeType::ValueSet);
		Instance->PostEditChangeProperty(ChangedEvent);
	}
	ConversationEditingPrivate::CompileAndFinishEdit(*Graph);
	return Node;
}

UConversationGraphNode* UConversationEditingSubsystem::AddTask(
	UConversationGraph* Graph, TSubclassOf<UConversationTaskNode> TaskClass, FVector2D Position, UEdGraphNode* LinkFrom)
{
	UConversationDatabase* Database = nullptr;
	if (!ConversationEditingPrivate::ResolveGraph(Graph, TEXT("Graph"), Database)
		|| !ConversationEditingPrivate::CheckPlaceable(*TaskClass, *UConversationTaskNode::StaticClass())
		|| !ConversationEditingPrivate::CheckPosition(Position) || !ConversationEditingPrivate::CheckEditable(*Database))
	{
		return nullptr;
	}
	ConversationEditingPrivate::FNodeContext FromContext;
	UEdGraphPin* FromPin = nullptr;
	if (LinkFrom)
	{
		if (!ConversationEditingPrivate::ResolveNode(LinkFrom, TEXT("LinkFrom"), FromContext))
		{
			return nullptr;
		}
		if (FromContext.Graph != Graph)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("LinkFrom (%s) is not a node of Graph.")
				, *ConversationEditingPrivate::NodeLabel(LinkFrom)));
			return nullptr;
		}
		FromPin = ConversationEditingPrivate::GetOutputPinOf(*LinkFrom, FromContext);
		if (!FromPin)
		{
			ConversationEditingPrivate::Raise(ConversationEditingPrivate::DescribePinless(*LinkFrom, FromContext, TEXT("output")));
			return nullptr;
		}
	}

	ConversationEditingPrivate::FRefusableEdit Transaction(LOCTEXT("AddTask", "Add Conversation Task"));
	ConversationEditingPrivate::ModifyForCompile(*Database);
	UConversationGraphNode* Node = ConversationEditingPrivate::CreateGraphNode(*Graph, UConversationGraphNode_Task::StaticClass(), *TaskClass
		, Position);
	if (FromPin)
	{
		// judged on the real node, so a project's IsOutBoundConnectionAllowed sees both instances; a refusal undoes the add
		ConversationEditingPrivate::FLinkEnds Ends;
		Ends.From = FromContext;
		Ends.To.Graph = Graph;
		Ends.To.Database = Database;
		Ends.Out = FromPin;
		Ends.In = Node->GetInputPin();
		const FConversationConnectionCheck Check = ConversationEditingPrivate::CheckConnection(Ends);
		if (!Check.bAllowed)
		{
			Transaction.Abort(*Database, { Node });
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("Cannot link %s to the new %s: %s Nothing was added.")
				, *ConversationEditingPrivate::NodeLabel(LinkFrom), *TaskClass->GetName(), *Check.Reason));
			return nullptr;
		}
		LinkFrom->Modify();
		if (!Graph->GetSchema()->TryCreateConnection(FromPin, Node->GetInputPin()))
		{
			Transaction.Abort(*Database, { Node });
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("The schema refused the link from %s to the new %s; nothing was added.")
				, *ConversationEditingPrivate::NodeLabel(LinkFrom), *TaskClass->GetName()));
			return nullptr;
		}
	}
	ConversationEditingPrivate::CompileAndFinishEdit(*Graph);
	return Node;
}

UConversationGraphNode* UConversationEditingSubsystem::AddSubNode(
	UConversationGraphNode* TaskNode, TSubclassOf<UConversationSubNode> SubNodeClass, int32 Index)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(TaskNode, TEXT("TaskNode"), Context))
	{
		return nullptr;
	}
	if (Context.Owner || !TaskNode->IsA<UConversationGraphNode_Task>())
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a task; requirements, choices and side effects attach to tasks only.")
			, *ConversationEditingPrivate::NodeLabel(TaskNode)));
		return nullptr;
	}
	UClass* GraphNodeClass = *SubNodeClass ? ConversationEditingPrivate::GraphNodeClassForSubNode(**SubNodeClass) : nullptr;
	if (!GraphNodeClass)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a requirement, choice or side effect class; the editor has no node for it.")
			, *GetNameSafe(*SubNodeClass)));
		return nullptr;
	}
	if (!ConversationEditingPrivate::CheckPlaceable(*SubNodeClass, *UConversationSubNode::StaticClass())
		|| !ConversationEditingPrivate::CheckEditable(*Context.Database))
	{
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddSubNode", "Add Conversation Subnode"));
	ConversationEditingPrivate::ModifyForCompile(*Context.Database);
	UConversationGraphNode* SubNode = NewObject<UConversationGraphNode>(Context.Graph, GraphNodeClass, NAME_None, RF_Transactional);
	UAIGraphNode::UpdateNodeClassDataFrom(*SubNodeClass, SubNode->ClassData);
	// appends and compiles once, as the task's context menu does
	TaskNode->AddSubNode(SubNode, Context.Graph);
	const int32 Appended = TaskNode->SubNodes.Num() - 1;
	const int32 Wanted = ConversationEditingPrivate::ClampInsertIndex(Index, Appended);
	if (Wanted != Appended)
	{
		TaskNode->SubNodes.RemoveAt(Appended);
		TaskNode->SubNodes.Insert(SubNode, Wanted);
		Context.Graph->UpdateAsset(/*UpdateFlags*/ 0);
	}
	ConversationEditingPrivate::FinishEdit(*Context.Database);
	return SubNode;
}

void UConversationEditingSubsystem::MoveSubNode(UConversationGraphNode* SubNode, UConversationGraphNode* NewTaskNode, int32 Index)
{
	ConversationEditingPrivate::FNodeContext SubContext;
	ConversationEditingPrivate::FNodeContext TaskContext;
	if (!ConversationEditingPrivate::ResolveNode(SubNode, TEXT("SubNode"), SubContext)
		|| !ConversationEditingPrivate::ResolveNode(NewTaskNode, TEXT("NewTaskNode"), TaskContext))
	{
		return;
	}
	if (!SubContext.Owner)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a subnode."), *ConversationEditingPrivate::NodeLabel(SubNode)));
		return;
	}
	if (TaskContext.Owner || !NewTaskNode->IsA<UConversationGraphNode_Task>())
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a task; subnodes move between tasks.")
			, *ConversationEditingPrivate::NodeLabel(NewTaskNode)));
		return;
	}
	if (SubContext.Database != TaskContext.Database)
	{
		ConversationEditingPrivate::Raise(FString::Printf(
			TEXT("%s belongs to %s, not to %s; a subnode moves within one database. Use CopyGraphNodes on its task for another.")
			, *ConversationEditingPrivate::NodeLabel(SubNode), *SubContext.Database->GetName(), *TaskContext.Database->GetName()));
		return;
	}
	if (!ConversationEditingPrivate::CheckEditable(*SubContext.Database))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveSubNode", "Move Conversation Subnode"));
	UConversationGraphNode* OldOwner = SubContext.Owner;
	ConversationEditingPrivate::ModifyForCompile(*SubContext.Database);
	// not DestroyNode: the subnode is kept, and the graph's remove path would invalidate its export
	OldOwner->RemoveSubNode(SubNode);
	SubNode->ParentNode = NewTaskNode;
	if (SubContext.Graph != TaskContext.Graph)
	{
		SubNode->Rename(nullptr, TaskContext.Graph, REN_DontCreateRedirectors);
	}
	NewTaskNode->SubNodes.Insert(SubNode, ConversationEditingPrivate::ClampInsertIndex(Index, NewTaskNode->SubNodes.Num()));
	NewTaskNode->OnSubNodeAdded(SubNode);
	SubContext.Graph->UpdateAsset(/*UpdateFlags*/ 0);
	if (SubContext.Graph != TaskContext.Graph)
	{
		TaskContext.Graph->UpdateAsset(/*UpdateFlags*/ 0);
	}
	ConversationEditingPrivate::FinishEdit(*SubContext.Database);
}

void UConversationEditingSubsystem::RemoveSubNode(UConversationGraphNode* SubNode)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(SubNode, TEXT("SubNode"), Context))
	{
		return;
	}
	if (!Context.Owner)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not a subnode; use RemoveGraphNode.")
			, *ConversationEditingPrivate::NodeLabel(SubNode)));
		return;
	}
	if (!ConversationEditingPrivate::CheckEditable(*Context.Database))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("RemoveSubNode", "Remove Conversation Subnode"));
	ConversationEditingPrivate::ModifyForCompile(*Context.Database);
	// ParentNode is transient and may be stale; DestroyNode detaches from it
	SubNode->ParentNode = Context.Owner;
	SubNode->DestroyNode();
	ConversationEditingPrivate::CompileAndFinishEdit(*Context.Graph);
}

namespace UE::ConversationGraph::Private
{
	TArray<UEdGraphNode*> OwningNodesOf(const UEdGraphPin& Pin)
	{
		TArray<UEdGraphNode*> Result;
		for (UEdGraphPin* Linked : Pin.LinkedTo)
		{
			Result.Add(Linked->GetOwningNode());
		}
		return Result;
	}
}

TArray<UEdGraphNode*> UConversationEditingSubsystem::GetOutputLinkedNodes(UEdGraphNode* Node)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Node"), Context))
	{
		return {};
	}
	UEdGraphPin* Pin = ConversationEditingPrivate::GetOutputPinOf(*Node, Context);
	if (!Pin)
	{
		ConversationEditingPrivate::Raise(ConversationEditingPrivate::DescribePinless(*Node, Context, TEXT("output")));
		return {};
	}
	return ConversationEditingPrivate::OwningNodesOf(*Pin);
}

TArray<UEdGraphNode*> UConversationEditingSubsystem::GetInputLinkedNodes(UEdGraphNode* Node)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Node"), Context))
	{
		return {};
	}
	UEdGraphPin* Pin = ConversationEditingPrivate::GetInputPinOf(*Node, Context);
	if (!Pin)
	{
		if (!Context.Owner && Node->IsA<UConversationGraphNode_EntryPoint>())
		{
			return {};
		}
		ConversationEditingPrivate::Raise(ConversationEditingPrivate::DescribePinless(*Node, Context, TEXT("input")));
		return {};
	}
	return ConversationEditingPrivate::OwningNodesOf(*Pin);
}

FConversationConnectionCheck UConversationEditingSubsystem::CanConnectNodes(UEdGraphNode* From, UEdGraphNode* To)
{
	ConversationEditingPrivate::FLinkEnds Ends;
	if (!ConversationEditingPrivate::ResolveLinkEnds(From, To, Ends))
	{
		return {};
	}
	return ConversationEditingPrivate::CheckConnection(Ends);
}

void UConversationEditingSubsystem::ConnectNodes(UEdGraphNode* From, UEdGraphNode* To)
{
	ConversationEditingPrivate::FLinkEnds Ends;
	if (!ConversationEditingPrivate::ResolveLinkEnds(From, To, Ends) || !ConversationEditingPrivate::CheckEditable(*Ends.From.Database))
	{
		return;
	}
	const FConversationConnectionCheck Check = ConversationEditingPrivate::CheckConnection(Ends);
	if (!Check.bAllowed)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("Cannot link %s to %s: %s"), *ConversationEditingPrivate::NodeLabel(From)
			, *ConversationEditingPrivate::NodeLabel(To), *Check.Reason));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("ConnectNodes", "Link Conversation Nodes"));
	ConversationEditingPrivate::ModifyLinkEnds(Ends);
	if (!Ends.From.Graph->GetSchema()->TryCreateConnection(Ends.Out, Ends.In))
	{
		// nothing changed; the record stands as an empty step
		Ends.From.Database->PostEditChange();
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("The schema refused the link from %s to %s.")
			, *ConversationEditingPrivate::NodeLabel(From), *ConversationEditingPrivate::NodeLabel(To)));
		return;
	}
	ConversationEditingPrivate::CompileAndFinishEdit(*Ends.From.Graph);
}

void UConversationEditingSubsystem::DisconnectNodes(UEdGraphNode* From, UEdGraphNode* To)
{
	ConversationEditingPrivate::FLinkEnds Ends;
	if (!ConversationEditingPrivate::ResolveLinkEnds(From, To, Ends) || !ConversationEditingPrivate::CheckEditable(*Ends.From.Database))
	{
		return;
	}
	if (!Ends.Out->LinkedTo.Contains(Ends.In))
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not linked to %s."), *ConversationEditingPrivate::NodeLabel(From)
			, *ConversationEditingPrivate::NodeLabel(To)));
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("DisconnectNodes", "Unlink Conversation Nodes"));
	ConversationEditingPrivate::ModifyLinkEnds(Ends);
	Ends.From.Graph->GetSchema()->BreakSinglePinLink(Ends.Out, Ends.In);
	ConversationEditingPrivate::CompileAndFinishEdit(*Ends.From.Graph);
}

UConversationGraphNode_Knot* UConversationEditingSubsystem::InsertRerouteNode(UEdGraphNode* From, UEdGraphNode* To, FVector2D Position)
{
	ConversationEditingPrivate::FLinkEnds Ends;
	if (!ConversationEditingPrivate::ResolveLinkEnds(From, To, Ends) || !ConversationEditingPrivate::CheckPosition(Position)
		|| !ConversationEditingPrivate::CheckEditable(*Ends.From.Database))
	{
		return nullptr;
	}
	if (!Ends.Out->LinkedTo.Contains(Ends.In))
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is not linked to %s; a reroute node goes on an existing link.")
			, *ConversationEditingPrivate::NodeLabel(From), *ConversationEditingPrivate::NodeLabel(To)));
		return nullptr;
	}

	// what UConversationGraphSchema::OnPinConnectionDoubleCicked does for the wire
	const FScopedTransaction Transaction(LOCTEXT("InsertRerouteNode", "Create Reroute Node"));
	ConversationEditingPrivate::ModifyLinkEnds(Ends);
	FGraphNodeCreator<UConversationGraphNode_Knot> NodeCreator(*Ends.From.Graph);
	UConversationGraphNode_Knot* Knot = NodeCreator.CreateNode(/*bSelectNewNode*/ false);
	Knot->NodePosX = static_cast<int32>(Position.X);
	Knot->NodePosY = static_cast<int32>(Position.Y);
	NodeCreator.Finalize();
	Ends.Out->BreakLinkTo(Ends.In);
	Ends.Out->MakeLinkTo(Knot->GetInputPin());
	Ends.In->MakeLinkTo(Knot->GetOutputPin());
	ConversationEditingPrivate::CompileAndFinishEdit(*Ends.From.Graph);
	return Knot;
}

void UConversationEditingSubsystem::RemoveGraphNode(UEdGraphNode* Node)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Node"), Context))
	{
		return;
	}
	if (Context.Owner)
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is a subnode of %s; use RemoveSubNode.")
			, *ConversationEditingPrivate::NodeLabel(Node), *ConversationEditingPrivate::NodeLabel(Context.Owner)));
		return;
	}
	if (!Node->IsA<UConversationGraphNode>() && !Node->IsA<UConversationGraphNode_Knot>())
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is neither a Conversation node nor a reroute node.")
			, *ConversationEditingPrivate::NodeLabel(Node)));
		return;
	}
	if (!Node->CanUserDeleteNode())
	{
		ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is read-only and cannot be deleted.")
			, *ConversationEditingPrivate::NodeLabel(Node)));
		return;
	}
	if (!ConversationEditingPrivate::CheckEditable(*Context.Database))
	{
		return;
	}

	// what FAIGraphEditor::DeleteSelectedNodes does per node
	const FScopedTransaction Transaction(LOCTEXT("RemoveGraphNode", "Delete Conversation Node"));
	ConversationEditingPrivate::ModifyForCompile(*Context.Database);
	Node->DestroyNode();
	ConversationEditingPrivate::CompileAndFinishEdit(*Context.Graph);
}

void UConversationEditingSubsystem::SetOutgoingOrder(UConversationGraphNode* From, const TArray<UEdGraphNode*>& OrderedTargets)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(From, TEXT("From"), Context))
	{
		return;
	}
	UEdGraphPin* OutputPin = ConversationEditingPrivate::GetOutputPinOf(*From, Context);
	if (!OutputPin)
	{
		ConversationEditingPrivate::Raise(ConversationEditingPrivate::DescribePinless(*From, Context, TEXT("output")));
		return;
	}
	TArray<UEdGraphNode*> Linked;
	for (const UEdGraphPin* Pin : OutputPin->LinkedTo)
	{
		if (Pin && Pin->GetOwningNode())
		{
			Linked.Add(Pin->GetOwningNode());
		}
	}
	for (UEdGraphNode* Target : OrderedTargets)
	{
		if (!Linked.Contains(Target))
		{
			ConversationEditingPrivate::Raise(FString::Printf(
				TEXT("%s is not linked from %s; OrderedTargets must be exactly the nodes GetOutputLinkedNodes(From) lists.")
				, *ConversationEditingPrivate::NodeLabel(Target), *ConversationEditingPrivate::NodeLabel(From)));
			return;
		}
		if (OrderedTargets.FilterByPredicate([Target](const UEdGraphNode* Other) { return Other == Target; }).Num() > 1)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is listed twice."), *ConversationEditingPrivate::NodeLabel(Target)));
			return;
		}
	}
	for (UEdGraphNode* Node : Linked)
	{
		if (!OrderedTargets.Contains(Node))
		{
			ConversationEditingPrivate::Raise(FString::Printf(
				TEXT("%s is linked from %s but missing from OrderedTargets; the whole set is ordered at once.")
				, *ConversationEditingPrivate::NodeLabel(Node), *ConversationEditingPrivate::NodeLabel(From)));
			return;
		}
	}
	for (UEdGraphNode* Target : OrderedTargets)
	{
		if (const UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(Target))
		{
			// the whole chain behind the target is walked in link order, so a split anywhere on it is out of X's reach
			TArray<const UConversationGraphNode_Knot*> Chain;
			while (Knot && !Chain.Contains(Knot) && Knot->GetOutputPin()->LinkedTo.Num() == 1)
			{
				Chain.Add(Knot);
				Knot = Cast<UConversationGraphNode_Knot>(Knot->GetOutputPin()->LinkedTo[0]->GetOwningNode());
			}
			if (Knot && Knot->GetOutputPin()->LinkedTo.Num() > 1)
			{
				const FString Where = Knot == Target ? Knot->GetName() : FString::Printf(TEXT("%s behind %s"), *Knot->GetName(), *Target->GetName());
				ConversationEditingPrivate::Raise(FString::Printf(
					TEXT("The reroute node %s splits into %d links; the order behind it is link order, not X order. ")
					TEXT("Link those nodes to %s directly to order them.")
					, *Where, Knot->GetOutputPin()->LinkedTo.Num(), *ConversationEditingPrivate::NodeLabel(From)));
				return;
			}
		}
		const UEdGraphPin* InputPin = nullptr;
		if (const UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(Target))
		{
			InputPin = Knot->GetInputPin();
		}
		else if (const UConversationGraphNode* GraphNode = Cast<UConversationGraphNode>(Target))
		{
			InputPin = GraphNode->GetInputPin();
		}
		for (const UEdGraphPin* OtherParentPin : InputPin ? InputPin->LinkedTo : TArray<UEdGraphPin*>())
		{
			const UConversationGraphNode* OtherParent = OtherParentPin && OtherParentPin != OutputPin
				? Cast<UConversationGraphNode>(OtherParentPin->GetOwningNode()) : nullptr;
			if (OtherParent)
			{
				ConversationEditingPrivate::Raise(FString::Printf(
					TEXT("%s is also linked from %s, whose children its X position orders too; order that parent's children or unlink it first.")
					, *ConversationEditingPrivate::NodeLabel(Target), *ConversationEditingPrivate::NodeLabel(OtherParent)));
				return;
			}
		}
	}
	if (!ConversationEditingPrivate::CheckEditable(*Context.Database))
	{
		return;
	}

	// strictly increasing X from the current leftmost, keeping the current spread when it is wider than a node
	constexpr int32 MinSpacing = 250;
	int32 MinX = TNumericLimits<int32>::Max();
	int32 MaxX = TNumericLimits<int32>::Lowest();
	for (const UEdGraphNode* Target : OrderedTargets)
	{
		MinX = FMath::Min(MinX, Target->NodePosX);
		MaxX = FMath::Max(MaxX, Target->NodePosX);
	}
	const int32 Spacing = OrderedTargets.Num() > 1 ? FMath::Max(MinSpacing, (MaxX - MinX) / (OrderedTargets.Num() - 1)) : MinSpacing;

	const FScopedTransaction Transaction(LOCTEXT("SetOutgoingOrder", "Order Conversation Nodes"));
	ConversationEditingPrivate::ModifyForCompile(*Context.Database);
	for (int32 Index = 0; Index < OrderedTargets.Num(); ++Index)
	{
		UEdGraphNode* Target = OrderedTargets[Index];
		Target->Modify();
		const int64 TargetX = static_cast<int64>(MinX) + static_cast<int64>(Index) * Spacing;
		Target->NodePosX = static_cast<int32>(FMath::Clamp<int64>(TargetX, MIN_int32, MAX_int32));
	}
	ConversationEditingPrivate::CompileAndFinishEdit(*Context.Graph);
}

TArray<UEdGraphNode*> UConversationEditingSubsystem::CopyGraphNodes(
	const TArray<UEdGraphNode*>& Nodes, UConversationGraph* TargetGraph, FVector2D Position)
{
	UConversationDatabase* TargetDatabase = nullptr;
	if (!ConversationEditingPrivate::ResolveGraph(TargetGraph, TEXT("TargetGraph"), TargetDatabase))
	{
		return {};
	}
	if (Nodes.IsEmpty())
	{
		ConversationEditingPrivate::Raise(TEXT("Nodes is empty."));
		return {};
	}
	UConversationGraph* SourceGraph = nullptr;
	for (UEdGraphNode* Node : Nodes)
	{
		ConversationEditingPrivate::FNodeContext Context;
		if (!ConversationEditingPrivate::ResolveNode(Node, TEXT("Nodes[]"), Context))
		{
			return {};
		}
		if (Context.Owner)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is a subnode of %s; copy the owning task, or use AddSubNode.")
				, *ConversationEditingPrivate::NodeLabel(Node), *ConversationEditingPrivate::NodeLabel(Context.Owner)));
			return {};
		}
		if (!Node->IsA<UConversationGraphNode>() && !Node->IsA<UConversationGraphNode_Knot>())
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is neither a Conversation node nor a reroute node.")
				, *ConversationEditingPrivate::NodeLabel(Node)));
			return {};
		}
		if (SourceGraph && Context.Graph != SourceGraph)
		{
			ConversationEditingPrivate::Raise(TEXT("Nodes belong to different graphs; copy from one graph at a time."));
			return {};
		}
		SourceGraph = Context.Graph;
		if (Nodes.FilterByPredicate([Node](const UEdGraphNode* Other) { return Other == Node; }).Num() > 1)
		{
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s is listed twice."), *ConversationEditingPrivate::NodeLabel(Node)));
			return {};
		}
	}
	// the copies are paired with their sources by GUID, so two sources with one GUID could not be told apart
	TSet<FGuid> SourceGuids;
	for (UEdGraphNode* Node : Nodes)
	{
		bool bDuplicate = false;
		SourceGuids.Add(Node->NodeGuid, &bDuplicate);
		if (bDuplicate)
		{
			ConversationEditingPrivate::Raise(FString::Printf(
				TEXT("%s shares its node GUID with another node in Nodes; fix the duplicate GUID first.")
				, *ConversationEditingPrivate::NodeLabel(Node)));
			return {};
		}
	}
	// a cycle among the copied nodes would come along, and a reroute-only cycle has no end for the compiler's walk; the copy refuses it
	const TSet<UEdGraphNode*> CopiedSet(Nodes);
	for (UEdGraphNode* Node : Nodes)
	{
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			for (const UEdGraphPin* Linked : Pin && Pin->Direction == EGPD_Output ? Pin->LinkedTo : TArray<UEdGraphPin*>())
			{
				if (Linked && Linked->GetOwningNode() && CopiedSet.Contains(Linked->GetOwningNode())
					&& ConversationEditingPrivate::ReachesThroughOutputs(*Linked->GetOwningNode(), *Node, &CopiedSet))
				{
					ConversationEditingPrivate::Raise(FString::Printf(TEXT("The copied nodes form a cycle through %s; nothing was copied.")
						, *ConversationEditingPrivate::NodeLabel(Node)));
					return {};
				}
			}
		}
	}
	if (!ConversationEditingPrivate::CheckPosition(Position) || !ConversationEditingPrivate::CheckEditable(*TargetDatabase))
	{
		return {};
	}

	ConversationEditingPrivate::FRefusableEdit Transaction(LOCTEXT("CopyGraphNodes", "Copy Conversation Nodes"));
	ConversationEditingPrivate::ModifyForCompile(*TargetDatabase);
	const FString Text = UE::ConversationGraph::Clipboard::ExportNodesToText(Nodes);
	// pastes, re-attaches subnodes, re-outers instances into the target database and compiles it
	const UE::ConversationGraph::Clipboard::FPastedNodes Pasted = UE::ConversationGraph::Clipboard::PasteNodesFromText(*TargetGraph, Text, Position);

	TArray<UEdGraphNode*> Copies;
	for (UEdGraphNode* Node : Nodes)
	{
		UEdGraphNode* Copy = nullptr;
		for (UEdGraphNode* EdNode : Pasted.Nodes)
		{
			if (EdNode && Pasted.NewToOldGuid.FindRef(EdNode->NodeGuid) == Node->NodeGuid)
			{
				Copy = EdNode;
				break;
			}
		}
		if (!Copy)
		{
			Transaction.Abort(*TargetDatabase, Pasted.Nodes);
			TargetGraph->UpdateAsset(/*UpdateFlags*/ 0);
			ConversationEditingPrivate::Raise(FString::Printf(TEXT("The paste produced no copy of %s; nothing was copied.")
				, *ConversationEditingPrivate::NodeLabel(Node)));
			return {};
		}
		Copies.Add(Copy);
	}
	ConversationEditingPrivate::FinishEdit(*TargetDatabase);
	return Copies;
}

// ------------------------------------------------------------------ //
// Debugger
// ------------------------------------------------------------------ //

namespace UE::ConversationGraph::Private
{
	bool CheckCanPlaceBreakpoint(UConversationGraphNode* GraphNode, FNodeContext& OutContext)
	{
		if (!ResolveNode(GraphNode, TEXT("GraphNode"), OutContext))
		{
			return false;
		}
		if (!GraphNode->CanPlaceBreakpoints())
		{
			Raise(FString::Printf(TEXT("%s cannot hold a breakpoint; breakpoints go on entry points and tasks."), *NodeLabel(GraphNode)));
			return false;
		}
		return true;
	}

	// A conversation lives in a game or PIE world; the editor world has a registry too, but nothing runs there.
	UConversationRegistry* ResolveRegistry(const UWorld* World, const TCHAR* Role)
	{
		if (!World)
		{
			Raise(FString::Printf(TEXT("%s is null."), Role));
			return nullptr;
		}
		UConversationRegistry* Registry = UConversationRegistry::GetFromWorld(World);
		if (!Registry)
		{
			Raise(FString::Printf(TEXT("%s has no Conversation registry; pass a game or PIE world."), *World->GetName()));
			return nullptr;
		}
		return Registry;
	}

	bool CheckInstance(const UConversationInstance* Instance)
	{
		if (!Instance)
		{
			Raise(TEXT("Instance is null."));
			return false;
		}
		if (Instance->HasAnyFlags(RF_ClassDefaultObject))
		{
			Raise(TEXT("Instance is a class default object, not a running conversation."));
			return false;
		}
		return true;
	}

	TArray<UConversationInstance*> ActiveConversationsOf(const UConversationRegistry& Registry)
	{
		TArray<UConversationInstance*> Result;
		const UWorld* World = Registry.GetWorld();
		for (TObjectIterator<UConversationInstance> It; It; ++It)
		{
			UConversationInstance* Instance = *It;
			if (Instance->GetWorld() == World && Instance->HasConversationStarted())
			{
				Result.Add(Instance);
			}
		}
		return Result;
	}

	// Instance is a checked instance of Registry's world
	FConversationInstanceState StateOf(const UConversationRegistry& Registry, UConversationInstance& Instance)
	{
		FConversationInstanceState State;
		State.Instance = &Instance;
		State.bStarted = Instance.HasConversationStarted();
		State.CurrentNodeGuid = Instance.GetCurrentNodeHandle().NodeGUID;
		State.Participants = Instance.GetParticipantList();
		State.CurrentChoices = Instance.GetCurrentUserConversationChoices();
		// the default StartConversation path leaves the graph unset; the node then names its database through the index
		const UConversationDatabase* Graph = Instance.GetActiveConversationGraph();
		State.CurrentNode = State.CurrentNodeGuid.IsValid() ? Registry.TryGetRuntimeNodeFromGUID(State.CurrentNodeGuid, Graph) : nullptr;
		if (State.CurrentNode)
		{
			State.Database = State.CurrentNode->GetTypedOuter<UConversationDatabase>();
		}
		else if (State.bStarted)
		{
			State.Database = Graph;
		}
		return State;
	}
}

bool UConversationEditingSubsystem::CanPlaceBreakpoint(UConversationGraphNode* GraphNode)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::ResolveNode(GraphNode, TEXT("GraphNode"), Context))
	{
		return false;
	}
	return GraphNode->CanPlaceBreakpoints();
}

void UConversationEditingSubsystem::SetBreakpoint(UConversationGraphNode* GraphNode, bool bEnabled)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::CheckCanPlaceBreakpoint(GraphNode, Context))
	{
		return;
	}
	UE::ConversationGraph::SetBreakpoint(*GraphNode, bEnabled);
}

void UConversationEditingSubsystem::RemoveBreakpoint(UConversationGraphNode* GraphNode)
{
	ConversationEditingPrivate::FNodeContext Context;
	if (!ConversationEditingPrivate::CheckCanPlaceBreakpoint(GraphNode, Context))
	{
		return;
	}
	UE::ConversationGraph::RemoveBreakpoint(*GraphNode);
}

TArray<FConversationBreakpoint> UConversationEditingSubsystem::GetBreakpoints(UConversationDatabase* Database)
{
	TArray<FConversationBreakpoint> Result;
	if (!ConversationEditingPrivate::CheckDatabase(Database))
	{
		return Result;
	}
	ConversationEditingPrivate::ForEachGraphNode(*Database, /*bIncludeSubNodes*/ false, [&Result](UConversationGraphNode& Node)
	{
		if (UE::ConversationGraph::HasBreakpoint(Node))
		{
			FConversationBreakpoint& Entry = Result.AddDefaulted_GetRef();
			Entry.GraphNode = &Node;
			Entry.NodeGuid = Node.NodeGuid;
			Entry.bEnabled = UE::ConversationGraph::HasEnabledBreakpoint(Node);
		}
	});
	return Result;
}

TArray<UConversationInstance*> UConversationEditingSubsystem::GetActiveConversations(UWorld* World)
{
	const UConversationRegistry* Registry = ConversationEditingPrivate::ResolveRegistry(World, TEXT("World"));
	return Registry ? ConversationEditingPrivate::ActiveConversationsOf(*Registry) : TArray<UConversationInstance*>();
}

FConversationInstanceState UConversationEditingSubsystem::GetConversationState(UConversationInstance* Instance)
{
	const UConversationRegistry* Registry = ConversationEditingPrivate::CheckInstance(Instance)
		? ConversationEditingPrivate::ResolveRegistry(Instance->GetWorld(), TEXT("Instance's world")) : nullptr;
	return Registry ? ConversationEditingPrivate::StateOf(*Registry, *Instance) : FConversationInstanceState();
}

TArray<UConversationInstance*> UConversationEditingSubsystem::GetActiveConversationsForDatabase(UWorld* World, UConversationDatabase* Database)
{
	TArray<UConversationInstance*> Result;
	UConversationRegistry* Registry = ConversationEditingPrivate::CheckDatabase(Database)
		? ConversationEditingPrivate::ResolveRegistry(World, TEXT("World")) : nullptr;
	if (!Registry)
	{
		return Result;
	}
	for (UConversationInstance* Instance : ConversationEditingPrivate::ActiveConversationsOf(*Registry))
	{
		const FConversationInstanceState State = ConversationEditingPrivate::StateOf(*Registry, *Instance);
		bool bMatches = State.Database == Database || (State.CurrentNodeGuid.IsValid() && Database->IsNodeReachable(State.CurrentNodeGuid));
		for (const FGuid& VisitedGuid : Instance->GetVisitedNodeGuids())
		{
			bMatches |= Database->IsNodeReachable(VisitedGuid);
		}
		if (bMatches)
		{
			Result.Add(Instance);
		}
	}
	return Result;
}

FConversationInstanceDebugState UConversationEditingSubsystem::GetConversationDebugState(UConversationInstance* Instance)
{
	FConversationInstanceDebugState Result;
	UConversationRegistry* Registry = ConversationEditingPrivate::CheckInstance(Instance)
		? ConversationEditingPrivate::ResolveRegistry(Instance->GetWorld(), TEXT("Instance's world")) : nullptr;
	if (!Registry)
	{
		return Result;
	}
	const FConversationInstanceState State = ConversationEditingPrivate::StateOf(*Registry, *Instance);
	if (State.Database && State.CurrentNodeGuid.IsValid())
	{
		Result.CurrentGraphNode = Cast<UConversationGraphNode>(State.Database->GetSourceGraphNodeFromGuid(State.CurrentNodeGuid));
	}
	Result.bSuspendedByBreakpoint = Instance->IsSuspendedByDebugger();
	Result.bDebugDataRecorded = UConversationInstance::ActiveDebuggerCounter > 0;
	Result.VisitedNodeGuids = Instance->GetVisitedNodeGuids().Array();
	for (const TPair<TWeakObjectPtr<const UConversationNode>, EConversationRequirementResult>& Pair : Instance->GetRequirementResults())
	{
		if (const UConversationNode* RequirementNode = Pair.Key.Get())
		{
			FConversationRequirementResultEntry& Entry = Result.RequirementResults.AddDefaulted_GetRef();
			Entry.RequirementNode = RequirementNode;
			Entry.Result = Pair.Value;
		}
	}
	return Result;
}

void UConversationEditingSubsystem::SetDebugDataRecording(bool bEnabled)
{
	UConversationEditingSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UConversationEditingSubsystem>() : nullptr;
	if (!Subsystem)
	{
		ConversationEditingPrivate::Raise(TEXT("No editor is running; debug data recording needs the editor."));
		return;
	}
	// ActiveDebuggerCounter counts open Conversation editors; a script hold adds one so instances record with none open
	// one count per subsystem however often it is asked, released on false or at shutdown, so the editors' own counts stay balanced
	if (bEnabled && !Subsystem->bHoldsDebugDataRecording)
	{
		++UConversationInstance::ActiveDebuggerCounter;
		Subsystem->bHoldsDebugDataRecording = true;
	}
	else if (!bEnabled && Subsystem->bHoldsDebugDataRecording)
	{
		--UConversationInstance::ActiveDebuggerCounter;
		Subsystem->bHoldsDebugDataRecording = false;
	}
}

// ------------------------------------------------------------------ //
// Registry queries
// ------------------------------------------------------------------ //

namespace UE::ConversationGraph::Private
{
	/** A visible database as the asset registry describes it, its compiled tags parsed as the runtime registry parses them. */
	struct FDatabaseRecord
	{
		FAssetData Asset;
		FString VirtualPath;
		TArray<FConversationEntryList> EntryTags;
		FGameplayTagContainer ExitTags;
		bool bActive = false;
		bool bCompiledDataOutOfDate = false;
	};

	FPrimaryAssetType ConversationDatabaseAssetType()
	{
		return FPrimaryAssetType(UConversationDatabase::StaticClass()->GetFName());
	}

	// A project without the primary asset type has no runtime index at all; an answer would be a confident "nothing is active".
	bool CheckPrimaryAssetType()
	{
		FPrimaryAssetTypeInfo TypeInfo;
		if (!UAssetManager::Get().GetPrimaryAssetTypeInfo(ConversationDatabaseAssetType(), TypeInfo))
		{
			Raise(TEXT("The project declares no ConversationDatabase primary asset type, so the runtime registry indexes no database;"
				" add a PrimaryAssetTypesToScan entry for ConversationDatabase (Project Settings, Asset Manager)."));
			return false;
		}
		return true;
	}

	// Whether the user can see the database in the content browser; a transient one is under no policy. Raises otherwise.
	bool CheckVisible(const UConversationDatabase& Database)
	{
		if (Database.GetOutermost() == GetTransientPackage())
		{
			return true;
		}
		const AssetScriptingUtils::EAssetAccess Access = AssetScriptingUtils::GetAssetAccess(Database, /*bRequireWritable*/ false);
		if (Access == AssetScriptingUtils::EAssetAccess::Allowed || Access == AssetScriptingUtils::EAssetAccess::ReadOnly)
		{
			return true;
		}
		Raise(FString::Printf(TEXT("%s is hidden in this editor."), *AssetScriptingUtils::ConvertToVirtualPath(Database)));
		return false;
	}

	// The registry's parse of the AssetRegistrySearchable tags (UConversationRegistry::BuildDependenciesGraph); a change there must land here too.
	void ParseCompiledTags(const FAssetData& Asset, FDatabaseRecord& OutRecord)
	{
		const FString EntryTagsString = Asset.GetTagValueRef<FString>(TEXT("EntryTags"));
		if (!EntryTagsString.IsEmpty())
		{
			FArrayProperty* EntryTagsProperty = FindFProperty<FArrayProperty>(UConversationDatabase::StaticClass(), TEXT("EntryTags"));
			check(EntryTagsProperty);
			EntryTagsProperty->ImportText_Direct(*EntryTagsString, &OutRecord.EntryTags, /*OwnerObject*/ nullptr, /*PortFlags*/ PPF_None);
		}
		const FString ExitTagsString = Asset.GetTagValueRef<FString>(TEXT("ExitTags"));
		if (!ExitTagsString.IsEmpty())
		{
			OutRecord.ExitTags.FromExportString(ExitTagsString);
		}
		OutRecord.bCompiledDataOutOfDate = UE::ConversationGraph::IsCompiledDataOutOfDate(Asset);
	}

	/** The databases the runtime registry indexes: the primary asset list filtered to active game feature plugins (BuildDependenciesGraph). */
	TSet<FSoftObjectPath> ActiveDatabasePaths()
	{
		TArray<FAssetData> Active;
		UAssetManager::Get().GetPrimaryAssetDataList(ConversationDatabaseAssetType(), Active);
		UGameFeaturesSubsystem::Get().FilterInactivePluginAssets(Active);
		TSet<FSoftObjectPath> Paths;
		for (const FAssetData& Asset : Active)
		{
			Paths.Add(Asset.GetSoftObjectPath());
		}
		return Paths;
	}

	// One pass over the visible databases; raises while the registry gathers or without the primary asset type.
	bool GatherDatabaseRecords(TArray<FDatabaseRecord>& OutRecords)
	{
		if (!CheckRegistryReady() || !CheckPrimaryAssetType())
		{
			return false;
		}
		const TSet<FSoftObjectPath> ActivePaths = ActiveDatabasePaths();
		UE::ConversationGraph::ForEachVisibleDatabaseAsset([&OutRecords, &ActivePaths](const FAssetData& Asset)
		{
			FDatabaseRecord& Record = OutRecords.AddDefaulted_GetRef();
			Record.Asset = Asset;
			Record.VirtualPath = AssetScriptingUtils::ConvertToVirtualPath(Asset.GetObjectPathString());
			Record.bActive = ActivePaths.Contains(Asset.GetSoftObjectPath());
			ParseCompiledTags(Asset, Record);
		});
		return true;
	}

	FString DescribeResolution(const FConversationEntryTagResolutionResult& Result)
	{
		TSet<FString> Databases;
		TSet<FString> ActiveDatabases;
		for (const FConversationEntryTagProvider& Provider : Result.Providers)
		{
			Databases.Add(Provider.DatabasePath);
			if (Provider.bActive)
			{
				ActiveDatabases.Add(Provider.DatabasePath);
			}
		}
		const FString Tag = Result.EntryTag.ToString();
		const int32 Active = ActiveDatabases.Num();
		const int32 Total = Databases.Num();
		switch (Result.Resolution)
		{
		case EConversationEntryTagResolution::Resolves:
			return FString::Printf(TEXT("%s resolves: %d of %d providing database(s) are active and one of them links the tag onward.")
				, *Tag, Active, Total);
		case EConversationEntryTagResolution::NoProvider:
			return FString::Printf(TEXT("%s is compiled by no visible database."), *Tag);
		case EConversationEntryTagResolution::NoActiveProvider:
			return FString::Printf(TEXT("%s is compiled by %d database(s), none of them active:")
				TEXT(" a database counts only as a ConversationDatabase primary asset inside an active game feature plugin."), *Tag, Total);
		case EConversationEntryTagResolution::ProvidersNotLoaded:
			return FString::Printf(
				TEXT("%s has %d active provider(s) of %d, at least one not loaded; call again with bLoadProviders to read its destinations.")
				, *Tag, Active, Total);
		case EConversationEntryTagResolution::ProvidersCompiledOutOfDate:
			return FString::Printf(
				TEXT("%s has %d active provider(s) of %d, at least one compiled by an older compiler; recompile and save them.")
				, *Tag, Active, Total);
		case EConversationEntryTagResolution::NoOutgoingLink:
		default:
			return FString::Printf(TEXT("%s has %d active provider(s) of %d, loaded and current, but their entry points link to nothing.")
				, *Tag, Active, Total);
		}
	}

	void AddLinkRow(TArray<FConversationDatabaseLink>& Rows, const FDatabaseRecord& Partner, const FGameplayTag& Tag)
	{
		const bool bListed = Rows.ContainsByPredicate([&Partner, &Tag](const FConversationDatabaseLink& Row)
		{
			return Row.DatabasePath == Partner.VirtualPath && Row.EntryTag == Tag;
		});
		if (!bListed)
		{
			FConversationDatabaseLink& Row = Rows.AddDefaulted_GetRef();
			Row.DatabasePath = Partner.VirtualPath;
			Row.EntryTag = Tag;
			Row.bActive = Partner.bActive;
		}
	}
}

FConversationEntryTagResolutionResult UConversationEditingSubsystem::ResolveEntryTag(FGameplayTag EntryTag, bool bLoadProviders)
{
	FConversationEntryTagResolutionResult Result;
	Result.EntryTag = EntryTag;
	if (!EntryTag.IsValid())
	{
		ConversationEditingPrivate::Raise(TEXT("EntryTag is invalid."));
		return Result;
	}
	TArray<ConversationEditingPrivate::FDatabaseRecord> Records;
	if (!ConversationEditingPrivate::GatherDatabaseRecords(Records))
	{
		return Result;
	}
	for (const ConversationEditingPrivate::FDatabaseRecord& Record : Records)
	{
		UConversationDatabase* Loaded = nullptr;
		bool bLoadTried = false;
		for (const FConversationEntryList& Entry : Record.EntryTags)
		{
			if (Entry.EntryTag != EntryTag)
			{
				continue;
			}
			if (!bLoadTried)
			{
				bLoadTried = true;
				Loaded = FindObject<UConversationDatabase>(nullptr, *Record.Asset.GetObjectPathString());
				if (!Loaded && bLoadProviders && Record.bActive)
				{
					// the registry's own load path for a database it indexes
					const FSoftObjectPath DatabasePath = Record.Asset.GetSoftObjectPath();
					Loaded = Cast<UConversationDatabase>(
						UAssetManager::GetStreamableManager().LoadSynchronous(DatabasePath, /*bManageActiveHandle*/ false));
					if (!Loaded)
					{
						ConversationEditingPrivate::Raise(FString::Printf(TEXT("%s failed to load."), *Record.VirtualPath));
						return FConversationEntryTagResolutionResult();
					}
				}
			}
			FConversationEntryTagProvider& Provider = Result.Providers.AddDefaulted_GetRef();
			Provider.DatabasePath = Record.VirtualPath;
			Provider.EntryIdentifier = Entry.EntryIdentifier;
			Provider.EntryNodeGuids = Entry.DestinationList;
			Provider.bActive = Record.bActive;
			Provider.bCompiledDataOutOfDate = Record.bCompiledDataOutOfDate;
			Provider.bLoaded = Loaded != nullptr;
			if (Loaded)
			{
				Provider.DestinationGuids = FConversationCompiler::GetEntryDestinationGuids(*Loaded, EntryTag, Entry.EntryIdentifier);
			}
		}
	}
	Result.Resolution = UE::ConversationGraph::ComputeEntryTagResolution(Result.Providers);
	Result.Description = ConversationEditingPrivate::DescribeResolution(Result);
	return Result;
}

TArray<FConversationDatabaseLink> UConversationEditingSubsystem::GetLinkedDatabases(UConversationDatabase* Database)
{
	TArray<FConversationDatabaseLink> Result;
	TArray<ConversationEditingPrivate::FDatabaseRecord> Records;
	if (!ConversationEditingPrivate::CheckDatabase(Database) || !ConversationEditingPrivate::CheckVisible(*Database)
		|| !ConversationEditingPrivate::GatherDatabaseRecords(Records))
	{
		return Result;
	}
	const FGameplayTagContainer& ExitTags = FConversationCompiler::GetExitTags(*Database);
	for (const ConversationEditingPrivate::FDatabaseRecord& Record : Records)
	{
		for (const FConversationEntryList& Entry : Record.EntryTags)
		{
			if (ExitTags.HasTagExact(Entry.EntryTag))
			{
				ConversationEditingPrivate::AddLinkRow(Result, Record, Entry.EntryTag);
			}
		}
	}
	return Result;
}

TArray<FConversationDatabaseLink> UConversationEditingSubsystem::GetLinkingDatabases(UConversationDatabase* Database)
{
	TArray<FConversationDatabaseLink> Result;
	TArray<ConversationEditingPrivate::FDatabaseRecord> Records;
	if (!ConversationEditingPrivate::CheckDatabase(Database) || !ConversationEditingPrivate::CheckVisible(*Database)
		|| !ConversationEditingPrivate::GatherDatabaseRecords(Records))
	{
		return Result;
	}
	FGameplayTagContainer EntryTags;
	for (const FConversationEntryList& Entry : FConversationCompiler::GetEntryTags(*Database))
	{
		EntryTags.AddTag(Entry.EntryTag);
	}
	for (const ConversationEditingPrivate::FDatabaseRecord& Record : Records)
	{
		for (const FGameplayTag& ExitTag : Record.ExitTags)
		{
			if (EntryTags.HasTagExact(ExitTag))
			{
				ConversationEditingPrivate::AddLinkRow(Result, Record, ExitTag);
			}
		}
	}
	return Result;
}

TArray<FGameplayTag> UConversationEditingSubsystem::GetCompiledEntryTags()
{
	TArray<FGameplayTag> Result;
	TArray<ConversationEditingPrivate::FDatabaseRecord> Records;
	if (!ConversationEditingPrivate::GatherDatabaseRecords(Records))
	{
		return Result;
	}
	for (const ConversationEditingPrivate::FDatabaseRecord& Record : Records)
	{
		for (const FConversationEntryList& Entry : Record.EntryTags)
		{
			if (Entry.EntryTag.IsValid())
			{
				Result.AddUnique(Entry.EntryTag);
			}
		}
	}
	return Result;
}

bool UConversationEditingSubsystem::IsDebugDataRecording()
{
	return UConversationInstance::ActiveDebuggerCounter > 0;
}

void UConversationEditingSubsystem::Deinitialize()
{
	if (bHoldsDebugDataRecording)
	{
		--UConversationInstance::ActiveDebuggerCounter;
		bHoldsDebugDataRecording = false;
	}
	Super::Deinitialize();
}

bool UConversationEditingSubsystem::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}

#undef LOCTEXT_NAMESPACE
