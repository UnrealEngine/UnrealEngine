# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Early stub out of a hit_result type for iteration
@experimental
hit_result<epic_internal><native> := struct:
    @experimental
    ThisEntity<public><native>:?entity
    @experimental
    ThisComponent<public><native>:?component
    @experimental
    OtherEntity<public><native>:?entity
    @experimental
    OtherComponent<public><native>:?component
    @experimental
    HitNormal<public><native>:vector3
    @experimental
    HitLocation<public><native>:vector3

@experimental
physics_component<native><epic_internal> := class<final><final_super>(component, enableable):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void

    @doc("Enable this object.")
    Enable<native><override>():void

    @doc("Disable this object.")
    Disable<native><override>():void

    @doc("Succeeds if the component is enabled, fails if it’s disabled.")
    IsEnabled<native><override>()<decides><transacts>:void

    @editable{EditorIgnoreAccessSpecifiers := true}
    # Need a replicated property to indicate to the client whether this is enabled
    @replicated("RepNotify")
    @experimental
    var Enabled<private><native>:logic=true

    OnRep_Enabled<private><native>():void

    @doc("Event signaled when the component experiences a blocking hit")
    @experimental
    HitEvent<public><native>:listenable(hit_result) = subscribable_event_intrnl(hit_result){}

    # Need a replicated property to indicate to the client whether this is a standalone component or wrapping actor based functionality
    @replicated("")
    @transient
    var bWantsImplementation<private><native>:logic = true

    #@editable
    #@experimental
    #VisibilityChannelResponseOverride<epic_internal><native>:?collision_channel_response = false

