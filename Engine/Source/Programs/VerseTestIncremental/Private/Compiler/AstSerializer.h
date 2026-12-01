// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/Ast/Expression.h"
#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Memory/MemoryView.h"

#include "uLang/Common/Containers/SharedPointer.h"

namespace VerseInc
{
// A desugared snippet
struct SAstSnippet
{
	uLang::TSPtr<CExprSnippet> _Root;
};

/**
 * Binary form of a desugared snippet. Equal trees save to equal bytes.
 * Only the nodes the desugarer makes are supported, and what analysis adds to a node is not saved.
 */
::TArray64<uint8> SaveAstSnippet(const CExprSnippet& Snippet);

/** Null if the blob is not one that SaveAstSnippet wrote. */
uLang::TSPtr<CExprSnippet> LoadAstSnippet(FMemoryView Blob);
} // namespace VerseInc

// A snippet is saved by Ness as the bytes SaveAstSnippet writes. The binding is in AstSerializer.cpp.
namespace Ness
{
template <> struct TTypename<VerseInc::SAstSnippet> { inline static constexpr std::string_view DeclName = "AstSnippet"; };
template <> struct TOccupancyOf<VerseInc::SAstSnippet> : FRequireAll {};
} // namespace Ness
