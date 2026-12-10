# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Assets }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }
using { /UnrealEngine.com/Temporary }

# Native base to support internal interfaces
@import_as("/Script/EntitySkeletalAnimation.UEntitySkeletalAnimationBase")
skeletal_animation_base<epic_internal><native> := class<epic_internal>{}

@doc("A modifier of skeletons, used to animate meshes using skeletal animation")
@experimental
@available{MinUploadedAtFNVersion := 4100}
skeletal_animation<public><native> := class<epic_internal><castable>(skeletal_animation_base, modifier(skeleton)):

    Evaluate<native><override>(InValue:skeleton)<reads>:skeleton

    # playable interface
    Play<epic_internal><native>()<transacts>:void
    Pause<epic_internal><native>()<transacts>:void
    Stop<epic_internal><native>()<transacts>:void
    @validator_ignore_access_specifiers
    var<private> IsPlaying<epic_internal><native>:logic = false
    StopEvent<epic_internal><native>:listenable() = subscribable_event_intrnl(){}
    PlayEvent<epic_internal><native>:listenable() = subscribable_event_intrnl(){}
    PauseEvent<epic_internal><native>:listenable() = subscribable_event_intrnl(){}

    @doc("Get this animation's lifetime, in seconds.{
         }Fails if an animation has an indefinite duration (i.e. it is not possible at the point of the call to tell how long the animation is){
         }Animations can be of infinite length (such as a looping animation)")
    GetDuration<epic_internal><native_callable>()<reads><decides>:float =
        false
        Inf

    @doc("Get a listenable event that will fire Offset seconds before this animation finishes.{
         }This can be useful for triggering crossfades as animations naturally finish{
         }Fails if this animation has an indefinite duration (i.e. it is not possible at the point of the call to tell how long the animation is){
         }If this animation has an infinite duration, then this event will never fire.")
    PreFinishEvent<epic_internal><native>(Offset:float)<transacts><decides>:listenable()

    # AutoPlay is to be replaced by the playable IsPlaying default.
    @doc("Controls if the `skeletal_animation` should play automatically when created.")
    @replicated("")
    AutoPlay<epic_internal><native>:logic = true

    # Get the current time
    GetSeconds<epic_internal><native>()<reads>:float

    # The time that this animation begins
	BeginTime<epic_internal><native>:float = 0.0

	# The time that this animation ends
	EndTime<epic_internal><native>:float = Inf

    # 
    # Implementation details
    # 

    # Internal accessor used to determine concrete looping status
    GetIsLooping<epic_internal><native_callable>()<reads>:logic = false

    # Set a property by name, used by asset digest hookup
    SetProperty<epic_internal><native>(PropertyName:string, NewValue:any)<transacts>:void

    # Internal asset reference
    @replicated("RepNotify")
    InternalAsset<epic_internal><native>:animation_asset = animation_sequence{}
    OnRep_InternalAsset<private><native>():void

    # Internal construction function, used to register implementations
    NativeConstructInternal<private><native>()<transacts>:void
    
    # Internal pre-finish event support
    PreFinishEventInternal<private><native>:listenable() = subscribable_event_intrnl(){}
    var PreFinishEventTimeInternal<private><native>:?float = false
    
    @replicated("RepNotify")
    @validator_ignore_access_specifiers
    var PlayCounter<private><native>:int = -1
    OnRep_PlayCounter<private><native>():void

    block:
        NativeConstructInternal()

# Internal helper function for making skeleton modifier stacks - used to ensure ownership
@experimental
@available{MinUploadedAtFNVersion := 4100}
MakeSkeletonModifierStack<native><epic_internal>()<converges>:modifier_stack(skeleton)
