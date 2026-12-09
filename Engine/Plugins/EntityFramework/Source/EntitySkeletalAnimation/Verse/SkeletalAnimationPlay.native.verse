# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@experimental
@available{MinUploadedAtFNVersion := 4100}
play_skeletal_animation_result<public> := struct<epic_internal>:
    
    @doc("The skeletal_animation that was played")
    Animation:skeletal_animation
    
    @doc("An easeable interface used to control blending")
    Easeable:easeable

# We cant bind directly to cancelable.Cancel right now due to compiler limitations, so this class provides a simple bridge
@experimental
@available{MinUploadedAtFNVersion := 4200}
cancelable_impl_internal<epic_internal> := class<epic_internal>(cancelable):
    Cancel<override>()<transacts>:void =
        Cancelable.Cancel()
    Cancelable<epic_internal>:cancelable

# We cant call EaseOut directly because it is overloaded and we dont yet have local functions, so this class provides a simple capture/call
@experimental
@available{MinUploadedAtFNVersion := 4200}
easeout_impl_internal<epic_internal> := class<epic_internal>:
    EaseOut()<transacts>:void =
        EasingModifier.EaseOut()
    EasingModifier<epic_internal>:easing_modifier(skeleton)

@doc("Play a skeletal_animation on an entity")
@experimental
@available{MinUploadedAtFNVersion := 4100}
(Entity:entity).PlaySkeletalAnimation<public>(Animation:skeletal_animation, ?EaseInWindow:easing_window = easing_window{}, ?EaseOutWindow:easing_window = easing_window{})<decides><transacts> : play_skeletal_animation_result =
    SkeletalAnimationInterface := has_skeletal_animation[Entity.GetComponent[mesh_component]]
    EasingModifier := easing_modifier(skeleton):
        Target := Animation
        EaseInWindow := EaseInWindow
        EaseOutWindow := EaseOutWindow
    Cancelable := SkeletalAnimationInterface.SkeletalAnimation.AddModifier(EasingModifier)

    # Subscribe to ease out when animation is nearly done
    if(PreFinishEvent := Animation.PreFinishEvent[EaseOutWindow.Duration + EaseOutWindow.Offset]):
        EaseOutImpl := easeout_impl_internal{EasingModifier := (local:)EasingModifier}
        PreFinishEvent.Subscribe(EaseOutImpl.EaseOut)

    # Subscribe to stop the animation on ease-out
    EasingModifier.PostEaseOutEvent.Subscribe(Animation.Stop)

    # Subscribe to remove from the stack once eased-out
    CancelableImpl := cancelable_impl_internal{Cancelable := (local:)Cancelable}
    EasingModifier.PostEaseOutEvent.Subscribe(CancelableImpl.Cancel)

    # Start playback
    Animation.Play()

    # Ease in the blend
    EasingModifier.EaseIn()

    play_skeletal_animation_result:
        Animation := Animation
        Easeable := EasingModifier
