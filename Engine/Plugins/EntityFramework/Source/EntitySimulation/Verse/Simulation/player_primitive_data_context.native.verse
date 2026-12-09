# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("This class is used for the per-player primitive data feature on mesh_components. Users can derive from it and add <predicts> fields {
    } and access this user data in callbacks subscribed to ComputePlayerPrimitiveDataEvent.")
@predicts_compatible
player_primitive_data_payload<native><epic_internal> := class:
    # Empty dummy function so this object can subscribe to the PlayerPrimitiveDataTransportEvent on the mesh_component
    # and thereby replicate any <predicts> fields on derived classes to the client.
    PredictsTransport<epic_internal>()<predicts>:void = {}

    # Self-method form is required as the Verse compiler can't yet bind a method on another object when subscribing.
    SubscribeToEvent<epic_internal>(Event:subscribable_event_intrnl())<transacts>:cancelable =
        Event.Subscribe(PredictsTransport)

@predicts_compatible
player_primitive_data_context<native><epic_internal> := class:
    Player<native><epic_internal><predicts>:player
    Entity<native><epic_internal><predicts>:entity
    UserData<native><epic_internal><predicts>:player_primitive_data_payload = player_primitive_data_payload{}

    # Writes a primitive data float at the given slot. Out-of-range writes are ignored.
    WriteFloat<epic_internal><native>(Index:int, Value:float)<predicts>:void

    # Writes four primitive data floats starting at the given slot. Out-of-range writes are ignored.
    WriteVector4<epic_internal><native>(Index:int, X:float, Y:float, Z:float, W:float)<predicts>:void
