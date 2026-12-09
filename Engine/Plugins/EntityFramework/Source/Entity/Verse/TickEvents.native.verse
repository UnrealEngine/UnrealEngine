# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Describes discrete phases of a frame update. Subscribe to members of the tick_events object to run code {
     }before or after the physics system has updated your object, allowing you to affect or react to these updates.")
tick_events<native><public> := class<epic_internal>:

    @doc("Listen `PrePhysics` to run your code before the physics system has updated your object this frame.")
    PrePhysics<public><native>:execution_listenable = execution_listenable{}

    # NOTE: Not exposed to UEFN users yet
    StartPhysics<epic_internal><native>:execution_listenable = execution_listenable{}
    DuringPhysics<epic_internal><native>:execution_listenable = execution_listenable{}
    EndPhysics<epic_internal><native>:execution_listenable = execution_listenable{}

    @doc("Listen `PostPhysics` to run your code after the physics system has updated your object this frame.")
    PostPhysics<public><native>:execution_listenable = execution_listenable{}

    # NOTE: Not exposed to UEFN users yet
    EndFrame<epic_internal><native>:execution_listenable = execution_listenable{}
