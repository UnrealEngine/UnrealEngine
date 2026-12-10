// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIGraphEditor.h"
#include "AIGraphNode.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "GraphEditor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::GameAIToolsTests
{
	/**
	 * Drives an AI graph toolkit's copy, cut, paste and duplicate commands the way the editor's menu does,
	 * and logs the graph after each step, one line per node, so two runs can be diffed.
	 * Holds references to the test, the toolkit and the graph it is given, so every one of them must outlive the driver.
	 * The same holds for whatever the two callbacks capture.
	 */
	class FToolkitCommandDriver
	{
	public:
		/**
		 * @param InTest receives the step log
		 * @param InToolkit the toolkit whose commands run; its focused graph editor is InGraphEditor
		 * @param InGraphEditor the editor of InGraph, whose selection the commands act on
		 * @param InGraph the graph the toolkit edits
		 * @param InListNodes the main-graph nodes to log, in graph order
		 * @param InDescribe one line for a node or a subnode
		 */
		FToolkitCommandDriver(FAutomationTestBase& InTest, FAIGraphEditor& InToolkit, const TSharedRef<SGraphEditor>& InGraphEditor
			, const UEdGraph& InGraph, TFunction<TArray<UAIGraphNode*>()> InListNodes, TFunction<FString(const UAIGraphNode&)> InDescribe)
			: Test(InTest)
			, Toolkit(InToolkit)
			, GraphEditor(InGraphEditor)
			, Graph(InGraph)
			, ListNodes(MoveTemp(InListNodes))
			, Describe(MoveTemp(InDescribe))
		{
		}

		UE_NONCOPYABLE(FToolkitCommandDriver);

		/** Logs one "[Step]" line per main-graph node and subnode, as the parity log reads them. */
		void LogStep(const TCHAR* Step) const
		{
			Test.AddInfo(FString::Printf(TEXT("[%s] main nodes=%d"), Step, Graph.Nodes.Num()));
			for (const UAIGraphNode* Node : ListNodes())
			{
				Test.AddInfo(FString::Printf(TEXT("[%s] %s"), Step, *Describe(*Node)));
				for (const UAIGraphNode* SubNode : Node->SubNodes)
				{
					Test.AddInfo(FString::Printf(TEXT("[%s]   sub %s"), Step, *Describe(*SubNode)));
				}
			}
		}

		/** Copies exactly Nodes, which stay selected. */
		void Copy(TConstArrayView<UEdGraphNode*> Nodes)
		{
			Select(Nodes);
			Toolkit.CopySelectedNodes();
		}

		/** Selects every node and copies the selection. */
		void CopyAll()
		{
			Toolkit.SelectAllNodes();
			Toolkit.CopySelectedNodes();
		}

		/** Selects every node, cuts the selection and logs "cut". */
		void CutAll()
		{
			Toolkit.SelectAllNodes();
			Toolkit.CutSelectedNodes();
			LogStep(TEXT("cut"));
		}

		/** Pastes onto the current selection and logs Step. */
		void Paste(const TCHAR* Step)
		{
			Toolkit.PasteNodes();
			LogStep(Step);
		}

		/** Pastes with exactly Nodes selected, which is how a copied subnode targets the node it lands on. */
		void PasteOnto(TConstArrayView<UEdGraphNode*> Nodes, const TCHAR* Step)
		{
			Select(Nodes);
			Paste(Step);
		}

		/** Selects every node, duplicates the selection and logs "duplicated". */
		void DuplicateAll()
		{
			Toolkit.SelectAllNodes();
			Toolkit.DuplicateNodes();
			LogStep(TEXT("duplicated"));
		}

	private:
		void Select(TConstArrayView<UEdGraphNode*> Nodes)
		{
			GraphEditor->ClearSelectionSet();
			for (UEdGraphNode* Node : Nodes)
			{
				GraphEditor->SetNodeSelection(Node, true);
			}
		}

		FAutomationTestBase& Test;
		FAIGraphEditor& Toolkit;
		TSharedRef<SGraphEditor> GraphEditor;
		const UEdGraph& Graph;
		TFunction<TArray<UAIGraphNode*>()> ListNodes;
		TFunction<FString(const UAIGraphNode&)> Describe;
	};
}
