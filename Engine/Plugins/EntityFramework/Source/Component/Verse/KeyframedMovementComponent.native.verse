# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }
using { /Verse.org/Verse }

@doc("Animate Scene Graph entities with keyframes.")
KeyframedMovement<public> := module:

    @doc("Base class for an animation easing function.")
    easing_function<native><public> := class<epic_internal><abstract><computes>:
        Evaluate<native><public>(Input:float):float

    @doc("Cubic bezier easing function. See CubicBezierEasingFunctions for some basic easing values.")
    @ignore_constructor_access_specifier
    cubic_bezier_easing_function<native><public> := class<epic_internal><concrete><computes>(easing_function):
        X0<native><public>:float = 0.0
        Y0<native><public>:float = 0.0
        X1<native><public>:float = 1.0
        Y1<native><public>:float = 1.0
        Evaluate<native><override>(Input:float):float

    @doc("`Linear` animations move at a constant speed.")
    linear_easing_function<native><public> := class<final><concrete><computes>(cubic_bezier_easing_function):
        X0<override>:float = 0.0
        Y0<override>:float = 0.0
        X1<override>:float = 1.0
        Y1<override>:float = 1.0

    @doc("`Ease` animations start slowly, speed up, then end slowly. The speed of the animation is slightly slower at the end than the start.")
    ease_cubic_bezier_easing_function<native><public> := class<final><concrete><computes>(cubic_bezier_easing_function):
        X0<override>:float = 0.25
        Y0<override>:float = 0.1
        X1<override>:float = 0.25
        Y1<override>:float = 1.0

    @doc("`EaseIn` animations start slow, then speed up towards the end.")
    ease_in_cubic_bezier_easing_function<native><public> := class<final><concrete><computes>(cubic_bezier_easing_function):
        X0<override>:float = 0.42
        Y0<override>:float = 0.0
        X1<override>:float = 1.0
        Y1<override>:float = 1.0

    @doc("`EaseOut` animations start fast, then slow down towards the end.")
    ease_out_cubic_bezier_easing_function<native><public> := class<final><concrete><computes>(cubic_bezier_easing_function):
        X0<override>:float = 0.0
        Y0<override>:float = 0.0
        X1<override>:float = 0.58
        Y1<override>:float = 1.0

    @doc("`EaseInOut` animations are similar to `Ease` but the start and end animation speed is symmetric.")
    ease_in_out_cubic_bezier_easing_function<native><public> := class<final><concrete><computes>(cubic_bezier_easing_function):
        X0<override>:float = 0.42
        Y0<override>:float = 0.0
        X1<override>:float = 0.58
        Y1<override>:float = 1.0

    @doc("Control how the animation plays back.")
    keyframed_movement_playback_mode_native<epic_internal><native> := enum:
        OneShot,
        Loop,
        PingPong

    @doc("Controls how the animation plays back.")
    keyframed_movement_playback_mode<native><public> := class<epic_internal><abstract><computes>{}

    @doc("Play once and stop.")
    oneshot_keyframed_movement_playback_mode<native><public> := class<final><concrete><computes>(keyframed_movement_playback_mode){}

    @doc("Play once and repeat indefinitely.")
    loop_keyframed_movement_playback_mode<native><public> := class<final><concrete><computes>(keyframed_movement_playback_mode){}

    @doc("Play continuously reversing direction at each end.")
    pingpong_keyframed_movement_playback_mode<native><public> := class<final><concrete><computes>(keyframed_movement_playback_mode){} 

    @doc("Represents a change in pose and scale over a duration.")
    keyframed_movement_delta<native><public> := class<final><concrete>:

        @doc("Represents a change in the transform relative to the previous keyframe or initial animation position. Translation and Scale are interpreted additively.")
        @editable
        Transform<native><public>:transform = transform{ Scale := vector3{ Forward := 0.0, Left := 0.0, Up := 0.0}}

        @doc("Duration of this keyframe in seconds.")
        @editable_number(float):
            MinValue:=option{0.0}
        Duration<native><public>:float = 0.0

        @doc("Easing function to use for playback.")
        @editable
        (keyframed_movement_delta:)Easing<native><public>:easing_function = linear_easing_function{}

    @doc("Play Command sent to clients to reconstruct the playback command")
    keyframed_movement_net_command<native><epic_internal> := enum{PlayFrom, HaltAt}

    @doc("Cubic Bezier function sent to clients to reconstruct the animation curves.")
    @replicatable
    cubic_bezier_easing_function_native<native><epic_internal> := struct<concrete>:
        X0<native><public>:float = 0.0
        Y0<native><public>:float = 0.0
        X1<native><public>:float = 1.0
        Y1<native><public>:float = 1.0

    @doc("Keyframe delta sent to clients to reconstruct the animation frames.")
    @replicatable
    keyframed_movement_delta_native<native><epic_internal> := struct<concrete>:
        Transform<native><public>:transform = transform{ Scale := vector3{ Forward := 0.0, Left := 0.0, Up := 0.0}}
        Duration<native><public>:float = 0.0
        (keyframed_movement_delta_native:)Easing<native><public>:cubic_bezier_easing_function_native = cubic_bezier_easing_function_native{ X0 := 0.0, Y0 := 0.0, X1 := 1.0, Y1 := 1.0 }

    @doc("Contains all the information needed for the client to reconstruct the entire animation command.")
    @replicatable
    keyframed_movement_command_data<native><epic_internal> := struct<concrete>:
        Command<native>:keyframed_movement_net_command = keyframed_movement_net_command.HaltAt
        CommandServerTime<native>:float = 0.0
        StartTimeForPlay<native>:float = 0.0
        ServerStartTimeForBlendOut<native>:?float = false
        BlendOutDuration<native>:float = 0.0
        HaltTransform<native>:transform = transform{}
        Keyframes<native>:[]keyframed_movement_delta_native = array{}
        PlaybackMode<native>:keyframed_movement_playback_mode_native = keyframed_movement_playback_mode_native.OneShot

    @doc("Provides teleportation and simple keyframe-based animation for an entity. Animations play back in the Pre-Physics tick phase.{
         } When animating an entity with a parent_constraint, animation will be relative to the parent entity.")
    keyframed_movement_component<native><public> := class<final><final_super>(component):

        #########################
        # Playable
        #########################

        @doc("Pause movement. Subsequently calling Play() will resume from the point in the animation when it was paused.")
        Pause<native><public>():void

        @doc("Begin or resume playback.")
        Play<native><public>():void

        @doc("Stop and reset transform to the initial state. Subsequently calling Play() will begin the animation anew.")
        Stop<public>():void = Stop(0.0)

        @doc("Stop and reset transform to the initial state. Subsequently calling Play() will begin the animation anew.")
        Stop<native><public>(BlendOutTime:float):void

        @doc("Get the event that fires when the animation is Stopped.")
        StoppedEvent<native><public>:listenable() = subscribable_event_intrnl(){}

        @doc("Get the event that fires when the animation begins or resumes Playing.")
        PlayedEvent<native><public>:listenable()=subscribable_event_intrnl(){}

        @doc("Get the event that fires when the animation is Paused.")
        PausedEvent<native><public>:listenable()=subscribable_event_intrnl(){}

        @doc("Is the animation currently playing?")
        IsPlaying<native><public>()<reads><decides>:void

        @doc("Is the animation paused?")
        IsPaused<native><public>()<reads><decides>:void

        @doc("Gets the duration in seconds this keyframed movement will take. Fails if a fixed duration is not known (ex: looping animations).")
        # Inf if known and infinite, false if unknown or not knowable on the server
        var<private> Duration<native><public>:?float = false

        @doc("Get the event that fires when the animations ends, failing if the animation is of infinite duration")
        # "Signaled when the entire animation is complete. This will only fire for `OneShot` animations."
        FinishedEvent<native><public>:listenable() = subscribable_event_intrnl(){}

        ##########################

        @doc("Stop any ongoing animation, sets the animation path and rebases it relative to the actor's current transform.{
             } Does not start playing until you call Play().")
        SetKeyframes<native><public>(RelativeKeyframes:[]keyframed_movement_delta, PlaybackMode:keyframed_movement_playback_mode):void

        @doc("Is there a valid set of playable keyframes?")
        HasValidAnimation<native><public>()<reads><decides>:void

        @doc("Signaled when any keyframe is reached. (Keyframe:int, IsReversed:logic).")
        KeyframeReachedEvent<native><public>:listenable(tuple(int, logic))=subscribable_event_intrnl(tuple(int, logic)){}
        
        # component interface
        OnInitializedInternal<native><override>():void
        OnEndSimulationInternal<native><override>():void

        OnRep__PendingCommand<native><epic_internal>():void

        @replicated("RepNotify")
        @validator_ignore_access_specifiers
        var _PendingCommand<native><epic_internal>:keyframed_movement_command_data = keyframed_movement_command_data{}

