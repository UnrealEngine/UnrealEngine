// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "InterfaceInstance.h"
#include "VerseModifierStackEntry.h"
#include "VerseRational.h"
#include "Cancelable.h"
#include "VerseModifier.h"
#include "StructUtils/StructView.h"
#include "Templates/ValueOrError.h"
#include "VerseModifierStackImpl.generated.h"

#define UE_API VERSEMODIFIER_API

struct FVerseValue;

namespace verse
{
class modifier;
class cancelable;
class modifier_stack;
class modifier_stack_entry;
}

// Entry wrapper to act as a public interface for entries
// Note: Not designed to be stored for any length of time or serialized. Does not implement GC.
struct FVerseModifierStackEntry
{
	friend verse::modifier_stack;

	FVerseModifierStackEntry(TNonNullPtr<const verse::modifier_stack> InStack, TNonNullPtr<verse::modifier_stack_entry> InEntry, TInterfaceInstance<verse::modifier> InModifier)
		: Stack(InStack)
		, Entry(InEntry)
		, Modifier(InModifier)
	{
	}

	// Get the modifier
	TInterfaceInstance<verse::modifier> GetModifier() const
	{
		return Modifier;
	}

	// When we try to network a modifier that is not part of our outer chain, modifiers that are not replicated as root objects must be duplicated 
	// to successfully replicate them
	UE_API void OverrideModifierForNetworking() const;
	UE_API static TOptional<TInterfaceInstance<verse::modifier>> OverrideModifierForNetworking(TInterfaceInstance<verse::modifier> InModifier, UObject* InOuter);

	TInterfaceInstance<verse::cancelable> GetCancelable() const
	{
		return Entry.Get();
	}

	// Get the stack that owns this entry
	TNonNullPtr<const verse::modifier_stack> GetStack() const
	{
		return Stack;
	}

private:
	TNonNullPtr<verse::modifier_stack_entry> GetEntry() const
	{
		return Entry;
	}

private:
	TNonNullPtr<const verse::modifier_stack> Stack;
	TNonNullPtr<verse::modifier_stack_entry> Entry;
	mutable TInterfaceInstance<verse::modifier> Modifier;
};

// Implementation wrapper that allows for hooks into modifier stacks for 'behind the scenes' work, such as animation.
UCLASS(MinimalAPI, Abstract)
class UVerseModifierStackImpl : public UObject
{
	GENERATED_BODY()

	friend verse::modifier_stack;
	friend verse::modifier_stack_entry;

private:
	// Called after a modifier is added to the stack (clients/servers/standalone)
	virtual void OnModifierAdded(const FVerseModifierStackEntry& InEntry) PURE_VIRTUAL(UVerseModifierStackImpl::OnModifierAdded,);

	// Called after a modifier is removed from the stack (clients/servers/standalone)
	virtual void OnModifierRemoved(const FVerseModifierStackEntry& InEntry) PURE_VIRTUAL(UVerseModifierStackImpl::OnModifierRemoved,);

	// Called after modifiers have been changed.
	// Called for each add/remove on the server/standalone, but can be called for bulk adds/removes on clients as entries are replicated
	virtual void OnModifiersChanged() PURE_VIRTUAL(UVerseModifierStackImpl::OnModifiersChanged,);

	// Called on clients after entries are replicated
	void OnEntriesReplicated();

public:
	// Get the stack that hosts this implementation
	UE_API TNonNullPtr<verse::modifier_stack> GetStack() const;

	// Get the number of stack entries
	UE_API int32 GetNumStackEntries() const;

	// Get the stack entry at the specified index. 
	// If the entry is not yet initialized (e.g. because of replication), an empty optional will be returned
	UE_API TOptional<FVerseModifierStackEntry> GetStackEntry(int32 InIndex) const;

	// A plain counter bumped on every structural mutation of this stack (add / remove / replicated change).
	uint32 GetStructureGeneration() const
	{
		return StructureGeneration;
	}

	// Bump the structure generation. Called from every site that structurally mutates the stack.
	void BumpStructureGeneration()
	{
		++StructureGeneration;
		OnStructureChanged();
	}

protected:
	// Called from every site that structurally mutates this stack.
	//
	// Implementations that maintain derived state should hook this rather than OnModifiersChanged. OnModifiersChanged is
	// only raised once a modifier object is actually present, so it does not fire when a replicated entry arrives ahead
	// of its modifier - which is the normal ordering on a client. This fires for every structural change.
	virtual void OnStructureChanged() {}

	// Wrapper around modifier_stack::NotifyEntryAdded to allow implementations to manage entry lifetime callbacks (such as those in serialized stacks)
	UE_API void NotifyEntryAdded(const FVerseModifierStackEntry& InEntry) const;

	// Wrapper around modifier_stack::NotifyEntryRemoved to allow implementations to manage entry lifetime callbacks (such as those in serialized stacks)
	UE_API void NotifyEntryRemoved(const FVerseModifierStackEntry& InEntry) const;

protected:
	// Set of current stack entries, used on clients to detect diffs and alloc/dealloc modifier impls
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> ReplicatedEntries;

private:
	// The stack that hosts this impl
	TNonNullPtr<verse::modifier_stack> StackPrivate{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

	// Plain transient, non-replicated structure counter. See GetStructureGeneration().
	uint32 StructureGeneration = 0;
};

#undef UE_API