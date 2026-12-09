# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

sound_component<native><public> := class<epic_internal><abstract><final_super>(component, property_changed_interface, enableable):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    
    # Begin Playable implementation
    @editable
    @replicated("")
    var<private> AutoPlay<public><native>:logic = true

    @doc("Play the sound asset")
    Play<public><native>()<predicts>:void

    @doc("Stop the sound asset")
    Stop<public><native>()<predicts>:void
    # End Playable implementation

    # Begin Enableable implementation
    @doc("Enable the sound component.")
    Enable<override><native>():void

    @doc("Disable the sound component.")
    Disable<override><native>():void

    @doc("Succeeds if the sound component is enabled, fails if it is disabled.")
    IsEnabled<override><native>()<decides><transacts>:void

    @editable
    @replicated("RepNotify")
    var<private> Enabled<public><native>:logic = true
    # End Enableable implementation
    
    @doc("The path to the sound asset")
    @validator_ignore_access_specifiers
    InternalMetaSoundAssetPath<epic_internal><native>:metasound = metasound{}
    
    # Need a replicated property to indicate to the client whether this is
    # a standalone component or wrapping actor based functionality
    @replicated("")
    @transient
    var bWantsImplementation<private><native>:logic=true

    @replicated("RepNotify")
    @transient
    var StartCounter<private><native>:int = -1

    # Playback state under Cadence: a one-shot counts every Play, a loop counts a Play made while already playing.
    var PlayingInternal<private><native><predicts>:logic = false
    var StartCountInternal<private><native><predicts>:int = 0

    # Synchronized server time of the last server Play (< 0 before the first), for first-sight checks on clients.
    @transient
    var LastPlayServerTimeInternal<private><native>:float = -1.0

    # Emitted by asset reflection so dedicated servers know whether the asset loops without loading it.
    @validator_ignore_access_specifiers
    LoopsInternal<epic_internal><native>:logic = false

    # The players the most recent play is presented to. Empty names no audience, which every client
    # presents, as Play does.
    # Written only by the authority, so every machine resolves a play against the same value.
    # No RepNotify: it is dirtied in the same call as StartCounter, and an object's whole received
    # state is applied before any of its RepNotifies run, so OnRep_StartCounter already reads it.
    @replicated("")
    @transient
    var PlayAudience<private><native>:[]player = array{}

    OnRep_StartCounter<private><native>():void
    OnRep_Enabled<private><native>():void
    OnRep_Sound<private><native>():void
    
    OnPropertyChangedFromVerse<native><override>(PropertyName:string)<transacts>:void