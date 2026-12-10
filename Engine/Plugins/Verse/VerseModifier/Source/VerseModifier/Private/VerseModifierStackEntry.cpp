// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseModifierStackEntry.h"
#include "VerseModifier.h"
#include "VerseModifierStack.h"
#include "UObject/CoreNetTypes.h"
#include "UObject/CoreNet.h"
#include "Verse.modifier_stack_entry.gen.ipp"

namespace verse
{

MODIFIER_STACK_ENTRY_IMPL();

bool modifier_stack_entry::IsSupportedForNetworking() const
{
	return true;
}

TInterfaceInstance<verse::modifier> modifier_stack_entry::GetModifier(FVerseValue const& __0)
{
	return Modifier->GetObject();
}

void modifier_stack_entry::OnRep_Modifier()
{
	Stack->NotifyEntryAdded(this, modifier_stack::ENotifyChanged::NotifyModifiersChanged);
}

}
