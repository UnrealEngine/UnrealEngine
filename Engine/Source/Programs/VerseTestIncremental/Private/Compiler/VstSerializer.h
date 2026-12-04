// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"

#include "Compiler/Legacy/Syntax/VstNode.h"

// A snippet with its nodes numbered in the order they are saved. The snippet is node 0.
struct SVstSnippet
{
	SVstSnippet() = default;

	// Numbers the nodes of Root, which must not change afterwards.
	explicit SVstSnippet(const VerseLegacy::Verse::Vst::TNodeRef<VerseLegacy::Verse::Vst::Snippet>& Root);

	VerseLegacy::Verse::Vst::TNodePtr<VerseLegacy::Verse::Vst::Snippet> _Root;

	// The nodes under _Root by index. Not saved: a node's index is its position in the saved bytes.
	TArray<const VerseLegacy::Verse::Vst::Node*> _Nodes;
};

/**
 * Binary form of a parsed snippet. Equal trees save to equal bytes.
 * Parent links and mapped AST nodes are not saved. Project, Package, Module and ParseError nodes are not supported.
 * If OutNodes is given, it gets the nodes in the order they are written.
 */
TArray64<uint8> SaveVstSnippet(const VerseLegacy::Verse::Vst::Snippet& Snippet, TArray<const VerseLegacy::Verse::Vst::Node*>* OutNodes = nullptr);

/** No root if the blob is not one that SaveVstSnippet wrote. */
SVstSnippet LoadVstSnippet(FMemoryView Blob);

// A snippet is saved by Ness as the bytes SaveVstSnippet writes. The binding is in VstSerializer.cpp.
namespace Ness
{
template <> struct TTypename<SVstSnippet> { inline static constexpr std::string_view DeclName = "VstSnippet"; };
template <> struct TOccupancyOf<SVstSnippet> : FRequireAll {};
} // namespace Ness
