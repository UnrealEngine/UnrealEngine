// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/Ast/AstName.h"
#include "Compiler/Ast/Expression.h"
#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"

#include "uLang/Common/Containers/SharedPointer.h"

namespace VerseInc
{
// Identifies one node of a snippet's Ast, in a way that survives edits elsewhere in the file.
//
// A node's id is a hash of its parent's id and of what the node is to its parent:
// - a definition that has a name: that name, so its id does not depend on what else is defined next to it;
// - anything else: its position among its parent's other children.
//
// In this snippet:
//
//     Base:int = 10
//     Twice(X:int):int = X + X
//
// changing `10` to `10 + 1` gives new ids only to nodes under that value: `Base` itself and its `int` keep theirs,
// as does everything in `Twice`. Adding a third definition changes no existing id.
// Renaming `Base` does change the ids of `Base` and everything in it: it counts as a new definition.
struct SAstNodeId
{
	// 0 is the snippet itself
	uint64 _Hash = 0;
};
NESS_REFLECT_STRUCT(VerseInc, SAstNodeId, void, _Hash);

// A desugared snippet
struct SAstSnippet
{
	SAstSnippet() = default;

	// Gives the nodes of Root their ids. Root must not change afterwards. Names is the list its names refer to.
	SAstSnippet(const uLang::TSRef<CExprSnippet>& Root, const CAstNameList& Names);

	// Null if the snippet has no such node
	const CExpressionBase* FindNode(const SAstNodeId& Id) const;

	// Position in _Nodes, INDEX_NONE if the snippet has no such node
	int32 FindNodeIndex(const SAstNodeId& Id) const;

	uLang::TSPtr<CExprSnippet> _Root;

	// Every node under _Root, in the order they are saved: a node, then what is under it
	::TArray<const CExpressionBase*> _Nodes;

	// The id of each of _Nodes. Not saved: they are worked out from the tree and _DefinitionNames.
	::TArray<SAstNodeId> _Ids;

	// A definition that has a name: its position in _Nodes, and a hash of the name
	struct SDefinitionName
	{
		int32 _NodeIndex = 0;
		uint64 _NameHash = 0;
	};

	// In the order of _Nodes. Saved, as a name's text cannot be read while a snippet is loaded.
	::TArray<SDefinitionName> _DefinitionNames;

	// An id and the position in _Nodes of the node that has it
	struct SIdIndex
	{
		uint64 _Hash = 0;
		int32 _NodeIndex = 0;
	};

	// Sorted by id, for FindNodeIndex. Not saved.
	::TArray<SIdIndex> _NodesById;
};

/**
 * Binary form of a desugared snippet. Equal trees save to equal bytes.
 * Only the nodes the desugarer makes are supported, and what analysis adds to a node is not saved.
 */
::TArray64<uint8> SaveAstSnippet(const SAstSnippet& Snippet);

/** Has no root if the blob is not one that SaveAstSnippet wrote. */
SAstSnippet LoadAstSnippet(FMemoryView Blob);
} // namespace VerseInc

// A snippet is saved by Ness as the bytes SaveAstSnippet writes. The binding is in AstSerializer.cpp.
namespace Ness
{
template <> struct TTypename<VerseInc::SAstSnippet> { inline static constexpr std::string_view DeclName = "AstSnippet"; };
template <> struct TOccupancyOf<VerseInc::SAstSnippet> : FRequireAll {};
} // namespace Ness
