// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"

#include "uLang/Syntax/VstNode.h"

/**
 * Binary form of a parsed snippet. Equal trees save to equal bytes.
 * Parent links and mapped AST nodes are not saved. Project, Package, Module and ParseError nodes are not supported.
 */
TArray64<uint8> SaveVstSnippet(const Verse::Vst::Snippet& Snippet);

/** Null if the blob is not one that SaveVstSnippet wrote. */
Verse::Vst::TNodePtr<Verse::Vst::Snippet> LoadVstSnippet(FMemoryView Blob);

// A snippet pointer is saved by Ness as the bytes SaveVstSnippet writes. The binding is in VstSerializer.cpp.
namespace Ness
{
template <> struct TTypename<Verse::Vst::TNodePtr<Verse::Vst::Snippet>> { inline static constexpr std::string_view DeclName = "VstSnippet"; };
template <> struct TOccupancyOf<Verse::Vst::TNodePtr<Verse::Vst::Snippet>> : FRequireAll {};
} // namespace Ness
