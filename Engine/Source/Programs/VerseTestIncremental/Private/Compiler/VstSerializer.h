// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"

#include "Compiler/Legacy/Syntax/VstNode.h"

// A snippet with its nodes in the order they are saved. The snippet is node 0.
// A node's id is a hash of the steps from the snippet down to it. The snippet's is 0.
// A step is what the node is to its parent and how many of those come before it.
// A definition that names something is found by the name, so one added or removed beside it does not change its id.
struct SVstSnippet
{
	SVstSnippet() = default;

	// Finds the nodes of InRoot, which must not change afterwards.
	explicit SVstSnippet(const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>& InRoot);

	// Null if no node has the id
	const VerseLegacy::Verse::Vst::Node* FindNode(uint64 Id) const;

	// The id of InNode, a node of the snippet. Searches the nodes.
	uint64 GetId(const VerseLegacy::Verse::Vst::Node& InNode) const;

	VerseLegacy::Verse::Vst::TNodePtr<VerseLegacy::Verse::Vst::Snippet> Root;

	// The nodes under Root by index. Not saved: a node's index is its position in the saved bytes.
	TArray<const VerseLegacy::Verse::Vst::Node*> Nodes;

	struct SIdIndex
	{
		uint64 Id = 0;
		int32 NodeIndex = 0;
	};

	// Every node, sorted by id
	TArray<SIdIndex> NodesById;
};

/**
 * Binary form of a parsed snippet. Equal trees save to equal bytes.
 * Parent links and mapped AST nodes are not saved. Project, Package, Module and ParseError nodes are not supported.
 */
TArray64<uint8> SaveVstSnippet(const SVstSnippet& Snippet);

/** No root if the blob is not one that SaveVstSnippet wrote. */
SVstSnippet LoadVstSnippet(FMemoryView Blob);

// A snippet is saved by Ness as the bytes SaveVstSnippet writes. The binding is in VstSerializer.cpp.
namespace Ness
{
template <> struct TTypename<SVstSnippet> { inline static constexpr std::string_view DeclName = "VstSnippet"; };
template <> struct TOccupancyOf<SVstSnippet> : FRequireAll {};
} // namespace Ness
