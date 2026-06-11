// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Verse.modifier_stack_entry.gen.h"

#define UE_API VERSEMODIFIER_API

class UVerseModifierStackImpl;
struct FVerseModifierStackEntry;

namespace verse
{

class modifier;
class modifier_stack;

enum class EModifierStackEntryImplNotifyState
{
	None,
	BoundToStack,
	Added,
};

class modifier_stack_entry : public UObject
{
	MODIFIER_STACK_ENTRY_DEF();

	friend modifier_stack;
	friend UVerseModifierStackImpl;
	friend FVerseModifierStackEntry;

	// UObject interface
	virtual bool IsSupportedForNetworking() const override;

	// Verse properties
	TVal<TInterfaceInstance<verse::modifier>> Modifier{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<TNonNullPtr<verse::modifier_stack>> Stack{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
	TVal<FVerseRational> Position;

	// Verse functions
	UE_API TInterfaceInstance<verse::modifier> GetModifier(FVerseValue const& Type); // const;
	UE_API void OnRep_Modifier();

	// Native properties
	EModifierStackEntryImplNotifyState ImplNotifyState = EModifierStackEntryImplNotifyState::None;
};

}

#undef UE_API