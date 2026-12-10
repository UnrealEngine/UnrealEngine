// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIGraphTypes.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "ConversationCompiler.h"
#include "ConversationDatabase.h"
#include "ConversationGraph.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphNode_Choice.h"
#include "ConversationGraphNode_EntryPoint.h"
#include "ConversationGraphNode_Knot.h"
#include "ConversationGraphNode_Requirement.h"
#include "ConversationGraphNode_SideEffect.h"
#include "ConversationGraphNode_Task.h"
#include "ConversationChoiceNode.h"
#include "ConversationEntryPointNode.h"
#include "ConversationRequirementNode.h"
#include "ConversationSideEffectNode.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphNode_Comment.h"
#include "Editor.h"
#include "IAssetTools.h"
#include "Misc/NamePermissionList.h"
#include "EdGraph/EdGraphPin.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Templates/Function.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/UnrealType.h"

/**
 * Builds Conversation Database fixtures the raw way, without the editing subsystem: graph nodes through
 * FGraphNodeCreator, subnodes through UAIGraphNode::AddSubNode, links through UEdGraphPin::MakeLinkTo. Nothing here
 * compiles except AddSubNode, which compiles as the editor's add menu does; call Compile for the rest.
 */
namespace UE::ConversationScriptingTest
{
	class FAssetSandbox : public FTestAssetSandbox
	{
	public:
		FAssetSandbox()
			: FTestAssetSandbox(TEXT("ConversationScriptingTest"))
		{
		}

		/** A database as the content browser's New Asset makes it: no graph until something asks for one. */
		UConversationDatabase* CreateDatabase() const
		{
			FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools");
			UObject* Asset = AssetToolsModule.Get().CreateAsset(UniqueName(TEXT("CVDB")), Folder(), UConversationDatabase::StaticClass(), nullptr);
			return Cast<UConversationDatabase>(Asset);
		}
	};

	/** Adds a source graph as the editor's first open does, without compiling it. */
	inline UConversationGraph* AddGraph(UConversationDatabase& Database)
	{
		UConversationGraph* Graph = FConversationCompiler::AddNewGraph(&Database, TEXT("ConversationGraph"));
		Graph->OnLoaded();
		Graph->Initialize();
		return Graph;
	}

	/** A graph node placed as the editor's add menu places one, with the instance class given. */
	template <typename TGraphNodeType>
	TGraphNodeType* AddNode(UConversationGraph& Graph, UClass* InstanceClass, int32 X, int32 Y)
	{
		FGraphNodeCreator<TGraphNodeType> Creator(Graph);
		TGraphNodeType* Node = Creator.CreateNode(/*bSelectNewNode*/ false);
		Node->ClassData = FGraphNodeClassData(InstanceClass, FString());
		Node->NodePosX = X;
		Node->NodePosY = Y;
		Creator.Finalize();
		return Node;
	}

	inline UConversationGraphNode* AddEntryPoint(UConversationGraph& Graph, const FGameplayTag& EntryTag, int32 X = 0, int32 Y = 0)
	{
		UConversationGraphNode* Node = AddNode<UConversationGraphNode_EntryPoint>(Graph, UConversationEntryPointNode::StaticClass(), X, Y);
		if (UConversationEntryPointNode* Instance = Node->GetRuntimeNode<UConversationEntryPointNode>())
		{
			Instance->EntryTag = EntryTag;
		}
		return Node;
	}

	inline UConversationGraphNode* AddTask(UConversationGraph& Graph, UClass* TaskClass, int32 X = 0, int32 Y = 0)
	{
		return AddNode<UConversationGraphNode_Task>(Graph, TaskClass, X, Y);
	}

	inline UConversationGraphNode_Knot* AddKnot(UConversationGraph& Graph, int32 X = 0, int32 Y = 0)
	{
		FGraphNodeCreator<UConversationGraphNode_Knot> Creator(Graph);
		UConversationGraphNode_Knot* Knot = Creator.CreateNode(/*bSelectNewNode*/ false);
		Knot->NodePosX = X;
		Knot->NodePosY = Y;
		Creator.Finalize();
		return Knot;
	}

	/** The graph node class the schema pairs with a subnode class: requirement, side effect or choice. */
	inline UClass* GraphNodeClassForSubNode(const UClass& SubNodeClass)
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

	/** Attaches a subnode the way the task's context menu does; this compiles the database. */
	inline UConversationGraphNode* AddSubNode(UConversationGraphNode& Owner, UClass& SubNodeClass)
	{
		UClass* GraphNodeClass = GraphNodeClassForSubNode(SubNodeClass);
		if (!ensureMsgf(GraphNodeClass, TEXT("%s is not a requirement, choice or side effect class"), *SubNodeClass.GetName()))
		{
			return nullptr;
		}
		UEdGraph* Graph = Owner.GetGraph();
		UConversationGraphNode* SubNode = NewObject<UConversationGraphNode>(Graph, GraphNodeClass, NAME_None, RF_Transactional);
		SubNode->ClassData = FGraphNodeClassData(&SubNodeClass, FString());
		Owner.AddSubNode(SubNode, Graph);
		return SubNode;
	}

	inline UEdGraphPin* OutputPinOf(UEdGraphNode& Node)
	{
		if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(&Node))
		{
			return Knot->GetOutputPin();
		}
		return CastChecked<UConversationGraphNode>(&Node)->GetOutputPin();
	}

	inline UEdGraphPin* InputPinOf(UEdGraphNode& Node)
	{
		if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(&Node))
		{
			return Knot->GetInputPin();
		}
		return CastChecked<UConversationGraphNode>(&Node)->GetInputPin();
	}

	/** Links From's output pin to To's input pin without the schema's checks and without compiling. */
	inline void Link(UEdGraphNode& From, UEdGraphNode& To)
	{
		OutputPinOf(From)->MakeLinkTo(InputPinOf(To));
	}

	/** Compiles as the editor does after an edit (no load-time refresh of class errors). */
	inline void Compile(UConversationDatabase& Database)
	{
		for (UEdGraph* Graph : Database.GetSourceGraphs())
		{
			CastChecked<UConversationGraph>(Graph)->UpdateAsset(/*UpdateFlags*/ 0);
		}
	}

	inline TArray<FGuid> GuidsOf(TConstArrayView<UConversationGraphNode*> Nodes)
	{
		TArray<FGuid> Result;
		Result.Reserve(Nodes.Num());
		for (const UConversationGraphNode* Node : Nodes)
		{
			Result.Add(Node->NodeGuid);
		}
		return Result;
	}

	inline TArray<FGuid> OutputConnectionsOf(const UConversationGraphNode& Node)
	{
		const UConversationNodeWithLinks* Instance = Node.GetRuntimeNode<UConversationNodeWithLinks>();
		return Instance ? Instance->OutputConnections : TArray<FGuid>();
	}

	/** A registered gameplay tag by index; an UncookedOnly module may not define native tags, so the specs borrow the project's. */
	inline FGameplayTag ProjectTag(int32 Index = 0)
	{
		FGameplayTagContainer AllTags;
		UGameplayTagsManager::Get().RequestAllGameplayTags(AllTags, /*OnlyIncludeDictionaryTags*/ false);
		return AllTags.IsValidIndex(Index) ? AllTags.GetByIndex(Index) : FGameplayTag();
	}

	/**
	 * Writes CompilerVersion through reflection, then refreshes the asset registry entry as a save would, so the registry
	 * reads the forced value.
	 */
	inline void ForceCompilerVersion(FAutomationTestBase& Test, UConversationDatabase& Target, int32 Version)
	{
		FIntProperty* Property = CastField<FIntProperty>(
			UConversationDatabase::StaticClass()->FindPropertyByName(TEXT("CompilerVersion")));
		if (!Test.TestNotNull(TEXT("UConversationDatabase::CompilerVersion, an int32 property"), Property))
		{
			return;
		}
		Property->SetPropertyValue_InContainer(&Target, Version);
		IAssetRegistry::GetChecked().AssetUpdateTags(&Target, EAssetRegistryTagsCaller::Uncategorized);
	}

	/** Denies a folder on an asset tools permission list for the scope. */
	struct FScopedFolderDenial
	{
		UE_NONCOPYABLE(FScopedFolderDenial)
		FScopedFolderDenial(const TSharedRef<FPathPermissionList>& InList, const FString& Folder)
			: List(InList), Owner(*FGuid::NewGuid().ToString())
		{
			List->AddDenyListItem(Owner, Folder);
		}
		~FScopedFolderDenial()
		{
			List->UnregisterOwner(Owner);
		}

	private:
		TSharedRef<FPathPermissionList> List;
		FName Owner;
	};

	/** Flags the editor as simulating for the scope, which the subsystem reads as PIE. */
	struct FScopedSimulatingInEditor
	{
		UE_NONCOPYABLE(FScopedSimulatingInEditor)
		FScopedSimulatingInEditor()
			: bWasSimulating(GEditor->bIsSimulatingInEditor)
		{
			GEditor->bIsSimulatingInEditor = true;
		}
		~FScopedSimulatingInEditor()
		{
			GEditor->bIsSimulatingInEditor = bWasSimulating;
		}

	private:
		bool bWasSimulating;
	};

	/** A comment node, the one node kind the graph holds that is neither a Conversation node nor a reroute node. */
	inline UEdGraphNode_Comment* AddCommentNode(UEdGraph& Graph)
	{
		FGraphNodeCreator<UEdGraphNode_Comment> Creator(Graph);
		UEdGraphNode_Comment* Comment = Creator.CreateNode(/*bSelectNewNode*/ false);
		Creator.Finalize();
		return Comment;
	}

	/** Runs Call under a script frame and returns the raised message, empty when nothing raised. */
	inline FString CaptureRaise(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	/** Runs Call under a script frame and asserts the raised message contains Expected. */
	inline void ExpectRaise(FAutomationTestBase& Test, const TCHAR* What, const TCHAR* Expected, TFunction<void()>&& Call)
	{
		const FString Message = CaptureRaise(MoveTemp(Call));
		Test.TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), What, *Message, Expected), Message.Contains(Expected));
	}

	/** Runs Call under a script frame and asserts nothing was raised. */
	inline void ExpectNoRaise(FAutomationTestBase& Test, const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Message = CaptureRaise(MoveTemp(Call));
		Test.TestTrue(FString::Printf(TEXT("%s raised nothing: '%s'"), What, *Message), Message.IsEmpty());
	}
}
