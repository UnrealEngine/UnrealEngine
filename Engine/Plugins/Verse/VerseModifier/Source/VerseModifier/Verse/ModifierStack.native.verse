# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }


@doc("Implemented by classes to provide a method for modification evaluation.")
@experimental
@available{MinUploadedAtFNVersion := 4100}
modifier<public><native>(t:type) := interface:

    Evaluate<public><native_callable>(InValue:t)<reads> : t

@doc("Modifier stacks provide an ordered application of modifiers.")
@experimental
@available{MinUploadedAtFNVersion := 4100}
modifier_stack<public><native>(t:type) := class(modifier(t)):

    @doc("Returns a t which is the input evaluated against each modifier in the stack, executed in position order.")
    Evaluate<override>(InValue:t)<reads>:t =
        EvaluateRecursiveInternal(InValue, 0)

    @doc("Insert a Modifier at Position in the stack.\n{
         }If multiple modifiers are added at the same position, they are applied such that the most recently added is the last evaluated.\n{
         }Returns a cancelable which can be used to remove Modifier from the stack.")
    AddModifier<public>(Modifier:modifier(t), Position:rational)<transacts>:cancelable =
        AddModifierInternal(Modifier, Position)

    # Recursive evaluation as we dont have a Reduce() function yet
    EvaluateRecursiveInternal<private>(InValue:t, Index:int)<reads>:t =
        EvaluateRecursiveInternal(Entries[Index].GetModifier(InValue).Evaluate(InValue), Index + 1) or InValue
        
    # Callback from cancellable entry that will remove the entry from the stack
    RemoveEntryInternal<internal><native>(EntryToRemove:modifier_stack_entry)<transacts>:void
    
    # Native impl backing AddModifier
    AddModifierInternal<internal><native>(Modifier:modifier(t), Position:rational)<transacts>:cancelable

    # Returns the current first position in the stack. If the stack is empty, this is the default position (0).
    var<private> FirstPosition<native><public>:rational = 0
    
    # Returns the current last position in the stack. If the stack is empty, this is the default position (0).
    var<private> LastPosition<native><public>:rational = 0

    # Internal array of active stack entries
    @replicated("RepNotify")
    @editable
    var Entries<native><epic_internal>:[]modifier_stack_entry = array{}

    OnRep_Entries<private><native>():void

# Modifier stack entry, for ordering/tracking lifetime/cancelable support
@experimental
@available{MinUploadedAtFNVersion := 4100}
modifier_stack_entry<epic_internal><native> := class<epic_internal>(cancelable):
    Cancel<override>()<transacts>:void =
        Stack.RemoveEntryInternal(Self)

    # Access modifier we hold - parametric function that adapts a native field base due to limited recursive parametric class support
    GetModifier<internal><native>(Type:t where t:type)<reads>:modifier(t)

    OnRep_Modifier<private><native>():void

    # The modifier we hold
    @replicated("RepNotify")
    @editable
    Modifier<epic_internal><native>:modifier(any)

    # Owner stack
    @replicated("")
    Stack<epic_internal><native>:modifier_stack(any)

    # Position we were inserted at
    @replicated("")
    @editable
    Position<epic_internal><native>:rational = 0
