# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /UnrealEngine.com/Temporary/UI }
using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Used to spawn a `particle_system` at the location of this entity. The `particle_system` will simulate while {
     }the `particle_system_component` is in the scene.\n{
     }\n{
     }Dependencies:\n{
     }  * `transform_component` on the entity positions the `particle_system`.")
particle_system_component<native><public> := class<final_super><epic_internal>(component, enableable, property_changed_interface):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void

    # Begin Enableable implementation
    @doc("Enables the simulation and rendering of this `particle_system`.")
    Enable<override><native>():void

    @doc("Disables the simulation and rendering of this `particle_system`.")
    Disable<override><native>():void

    @doc("Succeeds if the component is enabled, fails if it’s disabled.")
    IsEnabled<override><native>()<decides><transacts>:void

    @doc("Controls if the `particle_system_component` should start enabled.")
    @editable
    @replicated("RepNotify")
    var<private> Enabled<public><native>:logic = true
    # End Enableable implementation

    # Begin Playable implementation
    Play<public><native>()<predicts>:void

    Stop<public><native>()<predicts>:void

    @doc("Controls if the `particle_system_component` should play the simulation automatically when added to the scene, or when enabled from a disabled state.")
    @editable
    @replicated("")
    var<private> AutoPlay<public><native>:logic = true

    @doc("Controls if the `particle_system_component` should run a simulation preview in UEFN. This is {
         }separate from `AutoPlay` so users can control what starts in the game separately from the editor.")
    @editable{EditorIgnoreAccessSpecifiers := true}
    AutoPlayInEditor<private><native>:logic = true
    # End Playable implementation

    @validator_ignore_access_specifiers
    ParticleSystem<epic_internal><native>:particle_system = particle_system{}

    # Need a replicated property to indicate to the client whether this is a standalone component or wrapping actor based functionality
    @replicated("")
    @transient
    var bWantsImplementation<private><native>:logic = true

    @doc("Should the niagara component tick pre (default) or post physics?")
    @editable:
        EpicOnly := true
        EditorIgnoreAccessSpecifiers := true
    @category("Epic Internal")    
    TickPostPhysicsInternal<epic_internal><native>:logic = false

    # Counter to track playing or not playing and number of calls.  Incremented after each Play/Stop call, negative means not playing, positive means playing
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

    # Set functions called from the digest
	SetVariableBool<native><epic_internal>(PropertyName:string, Value:logic, MarkDirty:logic)<transacts>:void
    SetVariableInt32<native><epic_internal>(PropertyName:string, Value:int, MarkDirty:logic)<transacts>:void
    SetVariableFloat<native><epic_internal>(PropertyName:string, Value:float, MarkDirty:logic)<transacts>:void
    SetVariableVec2<native><epic_internal>(PropertyName:string, Value:(/UnrealEngine.com/Temporary/UI:)vector2, MarkDirty:logic)<transacts>:void
    SetVariableVec3<native><epic_internal>(PropertyName:string, Value:(/Verse.org/SpatialMath:)vector3, MarkDirty:logic)<transacts>:void
    SetVariablePosition<native><epic_internal>(PropertyName:string, Value:(/Verse.org/SpatialMath:)vector3, MarkDirty:logic)<transacts>:void
    SetVariableColor<native><epic_internal>(PropertyName:string, Value:(/Verse.org/Colors:)color, MarkDirty:logic)<transacts>:void

	SetVariableMaterial<native><epic_internal>(PropertyName:string, Value:?material, MarkDirty:logic)<transacts>:void
    SetVariableTexture<native><epic_internal>(PropertyName:string, Value:?texture, MarkDirty:logic)<transacts>:void
    SetVariableEntity<native><epic_internal>(PropertyName:string, Value:?entity, MarkDirty:logic)<transacts>:void

    SetVariableArrayBool<native><epic_internal>(PropertyName:string, Values:[]logic, MarkDirty:logic)<transacts>:void
	SetVariableArrayInt32<native><epic_internal>(PropertyName:string, Values:[]int, MarkDirty:logic)<transacts>:void
	SetVariableArrayFloat<native><epic_internal>(PropertyName:string, Values:[]float, MarkDirty:logic)<transacts>:void
	SetVariableArrayVec2<native><epic_internal>(PropertyName:string, Values:[](/UnrealEngine.com/Temporary/UI:)vector2, MarkDirty:logic)<transacts>:void
	SetVariableArrayVec3<native><epic_internal>(PropertyName:string, Values:[](/Verse.org/SpatialMath:)vector3, MarkDirty:logic)<transacts>:void
	SetVariableArrayPosition<native><epic_internal>(PropertyName:string, Values:[](/Verse.org/SpatialMath:)vector3, MarkDirty:logic)<transacts>:void
	SetVariableArrayColor<native><epic_internal>(PropertyName:string, Values:[](/Verse.org/Colors:)color, MarkDirty:logic)<transacts>:void

    #-TODO: property_changed_interface will be removed
    OnPropertyChangedFromVerse<native><override>(PropertyName: string)<transacts>:void

    OnRep_Enabled<private><native>():void
    OnRep_StartCounter<private><native>():void
