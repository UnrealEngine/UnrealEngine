// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIGraphNode.h"
#include "AIGraphTypes.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/UnrealString.h"
#include "EdGraph/EdGraph.h"
#include "Framework/Docking/TabManager.h"
#include "GraphEditor.h"
#include "Math/IntPoint.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Widgets/Docking/SDockTab.h"

namespace UE::GameAIToolsTests
{
	/** Runs Call under a script frame and returns the message of the script error it raised, or an empty string. */
	inline FString CaptureRaise(TFunction<void()> Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	/** Runs Call under a script frame and asserts on Test that the message of the script error it raised contains Expected. */
	inline void TestRaises(FAutomationTestBase& Test, const TCHAR* What, const TCHAR* Expected, TFunction<void()> Call)
	{
		const FString Message = CaptureRaise(MoveTemp(Call));
		Test.TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), What, *Message, Expected), Message.Contains(Expected));
	}

	/**
	 * The graph editor in a toolkit's tab TabId; null when the toolkit has no such tab.
	 * The live tab is taken when there is one; otherwise the tab is invoked, and only when a spawner is registered for it: a document
	 * tab (the Behavior Tree graph) has none, and invoking it logs a missing-spawner warning and opens a placeholder tab.
	 */
	inline TSharedPtr<SGraphEditor> FindGraphEditor(FAssetEditorToolkit* Toolkit, FName TabId)
	{
		const TSharedPtr<FTabManager> TabManager = Toolkit ? Toolkit->GetTabManager() : nullptr;
		TSharedPtr<SDockTab> GraphTab = TabManager.IsValid() ? TabManager->FindExistingLiveTab(FTabId(TabId)) : nullptr;
		if (!GraphTab.IsValid() && TabManager.IsValid() && TabManager->HasTabSpawner(TabId))
		{
			GraphTab = TabManager->TryInvokeTab(FTabId(TabId));
		}
		if (!GraphTab.IsValid() || GraphTab->GetContent()->GetType() != TEXT("SGraphEditor"))
		{
			return nullptr;
		}
		return StaticCastSharedRef<SGraphEditor>(GraphTab->GetContent());
	}

	/** The first node of class TNode in Graph, or null. */
	template <typename TNode>
	TNode* FindFirstNode(const UEdGraph& Graph)
	{
		for (UEdGraphNode* Node : Graph.Nodes)
		{
			if (TNode* Found = Cast<TNode>(Node))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/**
	 * A node of class TGraphNode added to Graph at Position: created, given a guid, added, placed and its pins allocated.
	 * InstanceClass becomes the node's ClassData when set; null leaves the class blank.
	 * TGraphNode is any node class with a ClassData member: a UAIGraphNode or a composite decorator's condition node.
	 */
	template <typename TGraphNode>
	TGraphNode* PlaceGraphNode(UEdGraph& Graph, UClass* InstanceClass, const FIntPoint& Position = FIntPoint::ZeroValue)
	{
		TGraphNode* Node = NewObject<TGraphNode>(&Graph, NAME_None, RF_Transactional);
		if (InstanceClass)
		{
			Node->ClassData = FGraphNodeClassData(InstanceClass, FString());
		}
		Node->CreateNewGuid();
		Graph.AddNode(Node, /*bUserAction*/false, /*bSelectNewNode*/false);
		Node->PostPlacedNewNode();
		Node->AllocateDefaultPins();
		Node->NodePosX = Position.X;
		Node->NodePosY = Position.Y;
		return Node;
	}

	/**
	 * A subnode of class TSubnode attached to Owner the way the editor's add menu attaches one.
	 * InstanceClass becomes the subnode's ClassData when set; null leaves the class blank, as for a composite decorator.
	 */
	template <typename TSubnode>
	TSubnode* AttachSubnode(UAIGraphNode& Owner, UClass* InstanceClass)
	{
		UEdGraph* Graph = Owner.GetGraph();
		TSubnode* Node = NewObject<TSubnode>(Graph, NAME_None, RF_Transactional);
		if (InstanceClass)
		{
			Node->ClassData = FGraphNodeClassData(InstanceClass, FString());
		}
		Owner.AddSubNode(Node, Graph);
		return Node;
	}
}
