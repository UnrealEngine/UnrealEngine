// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "CoreTypes.h"
#include "Hash/xxhash.h"
#include "Iris/Serialization/ReplicatedPropertiesChecksum.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

class FProperty;
class UEnum;
class UStruct;

namespace UE::Net::Private
{

/**
 * Written ahead of each element of the hash stream so that structure can never be confused with content.
 */
enum class EReplicatedPropertiesChecksumTag : uint8
{
	StructBegin = 1,
	StructEnd = 2,
	Property = 3,
	StructReference = 4,
	Enum = 5,
	NoEnum = 6,
};

/**
 * The only property flags folded into the checksum.
 */
inline constexpr EPropertyFlags ChecksummedPropertyFlags = CPF_RepSkip | CPF_RepNotify | CPF_Net;

/** Backstop for pathological reflection graphs. Cycles are handled by StructsOnStack, not by this. */
inline constexpr int32 MaxReplicatedPropertiesChecksumDepth = 64;

/**
 * Traversal state for one checksum computation.
 *
 * StructsOnStack is deliberately the set of structs currently being folded rather than a global visited set:
 * two sibling occurrences of the same struct each fold in full, so no discrimination is lost in the acyclic
 * case, and the value never depends on the traversal order of an unrelated part of the graph.
 */
struct FReplicatedPropertiesChecksumContext
{
	explicit FReplicatedPropertiesChecksumContext(EReplicatedPropertiesChecksumFlags InFlags)
		: Flags(InFlags)
	{
	}

	FXxHash64Builder Builder;
	EReplicatedPropertiesChecksumFlags Flags;
	TSet<const UStruct*, DefaultKeyFuncs<const UStruct*>, TInlineSetAllocator<16>> StructsOnStack;

	/** When set, the traversal also writes a breakdown to DetailsText. */
	FUtf8StringBuilderBase* DetailsText = nullptr;
	int32 Depth = 0;
};

void UpdateChecksumWithUint32(FXxHash64Builder& Builder, uint32 Value);
void UpdateChecksumWithUint64(FXxHash64Builder& Builder, uint64 Value);
void UpdateChecksumWithTag(FXxHash64Builder& Builder, EReplicatedPropertiesChecksumTag Tag);
void UpdateChecksumWithName(FXxHash64Builder& Builder, FName Name);
void UpdateChecksumWithEnum(FXxHash64Builder& Builder, const UEnum* Enum);

/** Folds Property and, unless SkipNestedStructMembers is set, whatever it contains. */
void UpdateChecksumWithProperty(FReplicatedPropertiesChecksumContext& Context, const FProperty* Property);

/** Folds Struct's name and its replicated members, walking super structs base first. */
void UpdateChecksumWithStruct(FReplicatedPropertiesChecksumContext& Context, const UStruct* Struct);

/** True if Property participates in the checksum given Context's flags. */
bool ShouldChecksumProperty(const FReplicatedPropertiesChecksumContext& Context, const FProperty* Property);

/** Arguments Net.Iris.PrintReplicatedPropertiesChecksum uses per flag. Shared so the logged hint and the parser cannot drift apart. */
inline constexpr const TCHAR* NotReplicatedPropertiesChecksumArg = TEXT("-notreplicated");
inline constexpr const TCHAR* SkipNestedPropertiesChecksumArg = TEXT("-skipnested");

/** Appends the arguments that make the console command reproduce Flags. */
void AppendReplicatedPropertiesChecksumCommandArgs(FStringBuilderBase& OutText, EReplicatedPropertiesChecksumFlags Flags);

}
