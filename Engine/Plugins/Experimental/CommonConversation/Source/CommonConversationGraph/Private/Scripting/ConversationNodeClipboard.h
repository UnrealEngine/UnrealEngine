// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

class UEdGraph;
class UEdGraphNode;

/**
 * A deliberate copy of the copy and paste logic of FAIGraphEditor (CopySelectedNodes and PasteNodesHere), stripped of
 * its Slate selection and clipboard handling, so that the shared AIGraph editor stays untouched by the scripting
 * subsystem. The two are meant to stay in step: a change to the editor's copy or paste belongs here as well, and so
 * does any work added to FConversationEditor::FixupPastedNodes, whose call the copy leaves out.
 * To unify them, extract that logic from FAIGraphEditor into a shared helper in the AIGraph module and call it from both.
 */
namespace UE::ConversationGraph::Clipboard
{
	/**
	 * Exports graph nodes to text the way the editor's copy does: every AI node brings its subnodes.
	 * @param Nodes Nodes to export, all from one graph; non-duplicable nodes (the graph root) are exported but skipped on paste, as in the editor.
	 * @return The text PasteNodesFromText and the editor's paste accept.
	 */
	FString ExportNodesToText(TConstArrayView<UEdGraphNode*> Nodes);

	/** What one paste produced. */
	struct FPastedNodes
	{
		/** Every imported node, subnodes included. */
		TSet<UEdGraphNode*> Nodes;
		/** The pasted nodes' new GUIDs mapped to the GUIDs they had in the text. */
		TMap<FGuid, FGuid> NewToOldGuid;
	};

	/**
	 * Imports text from ExportNodesToText into Graph the way the editor's paste does, with no node selected: a subnode
	 * whose parent is not in the text stays unattached. The caller owns the transaction, the graph owner's edit-change
	 * notification and marking its package dirty.
	 * @param Graph Target graph; a UAIGraph gets LockUpdates/UnlockUpdates, UpdateClassData and OnNodesPasted around the import.
	 * @param Text Output of ExportNodesToText or the editor's copy.
	 * @param Location Where the pasted top-level nodes are centred, keeping their relative layout.
	 * @return The imported nodes and their GUID mapping.
	 */
	FPastedNodes PasteNodesFromText(UEdGraph& Graph, const FString& Text, const FVector2D& Location);
}
