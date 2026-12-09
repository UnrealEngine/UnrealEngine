# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Input }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@doc("Input events scoped to an entity instead of a player. While Cadence runs they signal the input of whichever player possesses the entity (the Agent of its possessable_component), on the server and on every client that sees the entity.\n{
    } Subscribe <predicts> handlers here to predict an entity another player drives: a player_input's events reach only that player's own client.\n{
    } The possessing player must still enable the input_mapping, through its player_input.")
@available{MinUploadedAtFNVersion := 4000}
@deprecated{Message := "Subscribe to the player's input_events from player_input.GetInputEvents; Cadence forwards the owner's input to every client and derives the entity's driver from the subscription."}
possessed_input_component<native><public> := class<final_super><epic_internal>(component):

    @doc("Returns the input_events object for the given input_action, signaled with the possessing player's input for it.")
    GetInputEvents<public><native>(ActionToBind:input_action(t) where t:type):input_events(t)

    MakeLogicInputEvents<epic_internal><native_callable>():input_events(logic)=
        input_events(logic) {}
    MakeFloatInputEvents<epic_internal><native_callable>():input_events(float)=
        input_events(float) {}
    MakeVector3InputEvents<epic_internal><native_callable>():input_events((/Verse.org/SpatialMath:)vector3)=
        input_events((/Verse.org/SpatialMath:)vector3) {}
