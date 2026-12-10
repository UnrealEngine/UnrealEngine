# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }


@doc("Implemented by classes to provide a method for modification evaluation.")
@available{MinUploadedAtFNVersion := 4100}
modifier<public><native>(t:type) := interface<computes>:

    Evaluate<public><native_callable>(InValue:t)<reads> : t

@doc("Modifier stacks provide an ordered application of modifiers.")
@available{MinUploadedAtFNVersion := 4100}
modifier_stack<public><native>(t:type) := class(modifier(t)):

    @doc("Returns a t which is the input evaluated against each modifier in the stack, executed in stack order.")
    Evaluate<override>(InValue:t)<reads>:t =
        EvaluateRecursiveInternal(InValue, 0)

    @doc("Add a Modifier to the end of the stack, so it is evaluated after all existing modifiers.\n{
         }Returns a cancelable which can be used to remove Modifier from the stack.")
    AddModifier<public>(Modifier:modifier(t))<transacts>:cancelable =
        AddModifierInternal(Modifier)

    # Add a Modifier to the start of the stack, so it is evaluated before all existing modifiers.
    # Does not go through AddModifier, so overrides of AddModifier do not conflict.
    AddModifierToStart<epic_internal><native>(Modifier:modifier(t))<transacts>:cancelable

    # Recursive evaluation as we dont have a Reduce() function yet
    EvaluateRecursiveInternal<private>(InValue:t, Index:int)<reads>:t =
        if (Entry := Entries[Index]):
            EvaluateRecursiveInternal(Entry.GetModifier(InValue).Evaluate(InValue), Index + 1)
        else:
            InValue
        
    # Callback from cancellable entry that will remove the entry from the stack
    RemoveEntryInternal<internal><native>(EntryToRemove:modifier_stack_entry)<transacts>:void
    
    # Native impl backing AddModifier
    AddModifierInternal<internal><native>(Modifier:modifier(t))<transacts>:cancelable

    # Internal array of active stack entries
    @replicated("RepNotify")
    @editable
    var Entries<native><epic_internal>:[]modifier_stack_entry = array{}

    OnRep_Entries<private><native>():void

# Modifier stack entry, for ordering/tracking lifetime/cancelable support
@available{MinUploadedAtFNVersion := 4100}
modifier_stack_entry<epic_internal><native> := class<epic_internal>(cancelable):
    Cancel<override>()<transacts>:void =
        Stack.RemoveEntryInternal(Self)

    # Access modifier we hold - parametric function that adapts a native field base due to limited recursive parametric class support
    GetModifier<internal><native>(Type:t where t:type)<reads>:modifier(t)

    OnRep_Modifier<private><native>():void

    # The modifier we hold
    @replicated("RepNotify")
    @editable{EditorIgnoreAccessSpecifiers := true}
    Modifier<epic_internal><native>:modifier(any)

    # Owner stack
    @replicated("")
    @validator_ignore_access_specifiers
    Stack<epic_internal><native>:modifier_stack(any)
