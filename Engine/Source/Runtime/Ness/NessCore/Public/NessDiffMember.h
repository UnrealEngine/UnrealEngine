// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDiff.h"
#include "NessVisitMember.h"

#define UE_API NESSCORE_API
namespace Ness
{

// Like DiffStructs() except that the caller adds the FDiffNode of the struct itself, e.g. as a named member or super
[[nodiscard]] UE_API bool DiffMemberStructs(const void* A, const void* B, FBindId Id, const FBindContext& Ctx);
[[nodiscard]] UE_API bool DiffMemberStructs(const void* A, const void* B, FBindId Id, FDiffContext& Ctx);

// Diff named schema-bound members until It.GetNamedIndex() reaches End or, unless Ctx gathers all diffs, until the first diff
[[nodiscard]] UE_API bool DiffSchemaMembers(const void* A, const void* B, /* in-out */ FNamedMemberVisitor& It, uint16 End, const FBindContext& Ctx);
[[nodiscard]] UE_API bool DiffSchemaMembers(const void* A, const void* B, /* in-out */ FNamedMemberVisitor& It, uint16 End, FDiffContext& Ctx);

namespace Private
{

// Starts a new chain of sibling diff nodes when tracking diffs
struct FDiffSiblingScope
{
	explicit FDiffSiblingScope(const FBindContext&) {}
	explicit FDiffSiblingScope(FDiffContext& InCtx) : Ctx(&InCtx), OldLastSibling(InCtx.LastSibling) { InCtx.LastSibling = INDEX_NONE; }
	~FDiffSiblingScope() { if (Ctx) { Ctx->LastSibling = OldLastSibling; } }
	UE_NONCOPYABLE(FDiffSiblingScope);

	FDiffContext*	Ctx = nullptr;
	int32			OldLastSibling = INDEX_NONE;
};

} // namespace Private
} // namespace Ness
#undef UE_API