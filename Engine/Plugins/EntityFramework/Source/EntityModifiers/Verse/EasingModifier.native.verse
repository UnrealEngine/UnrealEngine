# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Verse/Easing }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("An easing function combined with a relative time window")
@experimental
@available{MinUploadedAtFNVersion := 4100}
easing_window<native><public> := struct<concrete>:
    @doc("Easing function to apply")
    (easing_window:)Easing<native>:type{_(:float)<reads>:float} = (/Verse.org/Verse/Easing:)EaseInOut
    
    @doc("Duration of the easing window in seconds")
    @editable
    Duration<native>:float = 0.3
    
    @doc("Offset of the easing window in seconds\n{
         }The offset allows the window to be moved later or earlier relative to the easing modifier’s internal timeline.\n{
         }For example, moving the ease-in window later (ie +Offset) would cause the blend to happen later - ie delay it.\n{
         }For -ve offsets to ease-in and +ve offsets to ease-out, this has the effect of allowing ‘frozen’ states of targets\n{ 
         }to be observed (for time-varying targets).")
    @editable
    Offset<native>:float = 0.0

@doc("Interface used to trigger easing behaviors")
@experimental
@available{MinUploadedAtFNVersion := 4100}
easeable<public> := interface<epic_internal>(cancelable):

    @doc("Trigger an ease-in.\n{
         }Triggering an ease-in again when already easing-in or when fully eased-in has no effect unless a different target weight is specified.")
    EaseIn<epic_internal>()<transacts>:void

    @doc("Trigger an ease-in providing a new ease-in window, overriding any previously provided window.\n{
         }Triggering an ease-in again when already easing-in or when fully eased-in has no effect unless a different target weight is specified.")
    EaseIn<epic_internal>(EaseInWindow:easing_window)<transacts>:void

    @doc("Trigger an ease-out.\n{
         }Triggering an ease-out again when already easing-out, or when fully eased-out has no effect")
    EaseOut<public>()<transacts>:void

    @doc("Trigger an ease-out. If an easing_window is provided here, then it will override any previously provided window.\n{
         }Triggering an ease-out again when already easing-out, or when fully eased-out has no effect")
    EaseOut<public>(EaseOutWindow:easing_window)<transacts>:void

    @doc("Event that gets called when an ease in is started.")
    EaseInEvent<epic_internal>:listenable()

    @doc("Event that gets called when an ease in is finished.")
    PostEaseInEvent<epic_internal>:listenable()

    @doc("Event that gets called when an ease out starts.")
    EaseOutEvent<epic_internal>:listenable()

    @doc("Event that gets called when an ease out finishes.")
    PostEaseOutEvent<epic_internal>:listenable()

# Native base to support internal interfaces
@import_as("/Script/EntityModifiers.UEntityEasingModifierBase")
easing_modifier_base<epic_internal><native> := class<epic_internal>{}

@doc("Modifier that eases in and out based around a duration, with timing based on a clock.\n{
     }The internal timeline begins when the modifier is eased-in and ends either:\n{
     }- When a timer of finite length expires.\n{
     }- When the modifier is removed from the stack via cancelable.Cancel().\n{
     }- When the modifier is eased out by calling EaseOut and the ease-out window completes.\n{
     }Target weight transitions from 0.0 to 1.0 over the duration of the ease-in window,\n{
     }then transitions from 1.0 to 0.0 over the duration of the easing away window.\n{
     }If the ease in/out windows overlap when applied relative to the target modifier's timeline,\n{
     }then the weight is the product of each window’s weight.\n{
     }The easing out window is applied when either the internal timeline reaches the window, or the modifier is\n{
     }cancelled on the stack, whichever occurs earlier.")
@experimental
@available{MinUploadedAtFNVersion := 4100}
easing_modifier<native><epic_internal>(t:type) := class<epic_internal><final>(easing_modifier_base, modifier(t), easeable):

    Evaluate<native><override>(InValue:t)<reads> : t

    @doc("Trigger an ease-in.\n{
         }Triggering an ease-in again when already easing-in or when fully eased-in has no effect unless a different target weight is specified.")
    EaseIn<native><override>()<transacts>:void

    @doc("Trigger an ease-in providing a new ease-in window, overriding any previously provided window.\n{
         }Triggering an ease-in again when already easing-in or when fully eased-in has no effect unless a different target weight is specified.")
    EaseIn<native><override>((local:)EaseInWindow:easing_window)<transacts>:void

    @doc("Trigger an ease-out.\n{
         }Triggering an ease-out again when already easing-out, or when fully eased-out has no effect")
    EaseOut<native><override>()<transacts>:void

    @doc("Trigger an ease-out. If an easing_window is provided here, then it will override any previously provided window.\n{
         }Triggering an ease-out again when already easing-out, or when fully eased-out has no effect")
    EaseOut<native><override>((local:)EaseOutWindow:easing_window)<transacts>:void

    Cancel<override>()<transacts>:void =
        EaseOut(easing_window{Duration:=0.0})

    @doc("Target to transition into or out from")
    @editable
    @replicated("RepNotify")
    Target<native><epic_internal>:modifier(t)

    @doc("Easing to apply when easing in (i.e. 'towards' the target).")
    EaseInWindow<native><epic_internal>:easing_window = easing_window{}

    @doc("Easing to apply when easing out (i.e. 'away from' the target).")
    EaseOutWindow<native><epic_internal>:easing_window = easing_window{}

    @doc("Event that gets called when an ease in is started.")
    EaseInEvent<native><override>:listenable() = subscribable_event_intrnl(){}

    @doc("Event that gets called when an ease in is finished.")
    PostEaseInEvent<native><override>:listenable() = subscribable_event_intrnl(){}

    @doc("Event that gets called when an ease out starts.")
    EaseOutEvent<native><override>:listenable() = subscribable_event_intrnl(){}

    @doc("Event that gets called when an ease out finishes.")
    PostEaseOutEvent<native><override>:listenable() = subscribable_event_intrnl(){}

    OnRep_Target<private><native>():void
    
    # Internal construction function, used to register implementations
    NativeConstructInternal<private><native>()<transacts>:void

    block:
        NativeConstructInternal()
