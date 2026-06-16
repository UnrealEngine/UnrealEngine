// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Verse.modifier_stack.gen.h"
#include "VerseModifierStackImpl.h"
#include "VerseModifierStack.generated.h"

#define UE_API VERSEMODIFIER_API

struct FVerseRational;
class USkeletalMeshDefaultModifierStackUserData;
class UMeshEntityComponentImpl_Skinned;

UCLASS(MinimalAPI)
class UVerseModifierStackBaseInternal : public UObject
{
	GENERATED_BODY()

public:
	// Set the type of implementation that this stack will use.
	// Note: This should be deducible from the modifier stack's parameterized type, but that is unavailable to us at present
	void SetImplClass(TSubclassOf<UVerseModifierStackImpl> InImplClass)
	{
		ImplClass = InImplClass;
	}

	// Get the type of implementation that this stack will use (can be null)
	TSubclassOf<UVerseModifierStackImpl> GetImplClass() const
	{
		return ImplClass;
	}

protected:
	// Serialized class used for the backing implementation
	UPROPERTY()
	TSubclassOf<UVerseModifierStackImpl> ImplClass;

	// Non-serialized implementation object, lazily created according to the serialized ImplClass
	UPROPERTY(Transient)
	mutable TObjectPtr<UVerseModifierStackImpl> Impl;
};

namespace verse
{

class modifier_stack_entry;

class modifier_stack : public UVerseModifierStackBaseInternal
{
	MODIFIER_STACK_DEF();

	friend UVerseModifierStackImpl;
	friend modifier_stack_entry;

	friend ::USkeletalMeshDefaultModifierStackUserData;
	friend ::UMeshEntityComponentImpl_Skinned;

public:
#if WITH_EDITOR
	// Editor-only function used to setup any newly added modifiers
	UE_API void SetupNewModifiersForEditor(UClass* InClass);

	// Editor-only function used to modify the type of a modifier held on a stack entry
	UE_API void EditModifierForEditor(TNonNullPtr<modifier_stack_entry> InEntry, UClass* InClass);
#endif

	// Get the implementation of this stack, cast to the specified type
	template<typename ImplType>
	TNonNullPtr<ImplType> GetImplChecked() const
	{
		return CastChecked<ImplType>(GetImpl());
	}

	// Notify the stack that some of a modifier's resources have become ready.
	// Note that there may still be other resources that need to become ready, so this call alone may not result in a modifier getting a 
	// OnModifierAdded callback.
	UE_API void NotifyModifierResourcesReady();

#if WITH_SERVER_CODE
	// Callback for modifiers that defer cancellation so they can remove themselves
	UE_API void CancelOnServer(TInterfaceInstance<verse::cancelable> InCancelable);
#endif

protected:
	// UObject interface
	UE_API virtual bool IsSupportedForNetworking() const override;

	UE_API UVerseModifierStackImpl* GetImpl() const;

private:
	// Verse functions
	UE_API TInterfaceInstance<cancelable> AddModifierInternal(TInterfaceInstance<verse::modifier> Modifier, FVerseRational Position); // const;
	UE_API void RemoveEntryInternal(TNonNullPtr<modifier_stack_entry> EntryToRemove); // const;
	UE_API void OnRep_Entries();

	// Verse fields
	TPtr<FVerseRational> FirstPosition;
	TPtr<FVerseRational> LastPosition;
	TPtr<TArray<TNonNullPtr<modifier_stack_entry>>> Entries;

private:
	enum class ENotifyChanged
	{
		// Do not call OnModifiersChanged (e.g. for bulk calls)
		DoNotNotifyModifiersChanged,

		// Call OnModifiersChanged
		NotifyModifiersChanged,
	};

	// Notify stack & modifier implementations of an addition to the stack
	// Handles notifying the stack impl if requested, optionally notifies the modifier impl depending on the modifier's replication
	// @return whether the stack impl should be informed of a change
	bool NotifyEntryAdded(TNonNullPtr<verse::modifier_stack_entry> InEntry, ENotifyChanged InNotifyModifiersChanged);

	// Notify stack & modifier implementations of a removal from the stack
	// Handles notifying the stack impl if requested, optionally notifies the modifier impl depending on modifier's replication
	// @return whether the stack impl should be informed of a change
	bool NotifyEntryRemoved(TNonNullPtr<verse::modifier_stack_entry> InEntry, ENotifyChanged InNotifyModifiersChanged);

	// Utilty function to get an entry wrapper. Optional can be unset if objects are unset/non-replicated etc.
	UE_API TOptional<FVerseModifierStackEntry> GetStackEntry(int32 InIndex) const;

	// Number of entries currently on the stack.
	UE_API int32 GetNumStackEntries() const;

	// Construct a modifier of the given class (outered to this stack) and add it at the given position.
	//
	// NOT a general-purpose way to add modifiers, do not reuse this! It exists solely for the
	// temporary skeletal-mesh default-modifier seeding bridge, which rebuilds a stack from persisted
	// descriptor data. Expected to be made editor-only once virtual_class removes the runtime seeding bridge.
	UE_API void AddModifierByClass(UClass* ModifierClass, FVerseRational const& Position);

private:
	void CheckSorted() const;
	static bool RationalLessThan(const FVerseRational& A, const FVerseRational& B);
};

}

#undef UE_API
