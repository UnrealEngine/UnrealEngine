# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

# predicts v2 stopgap (internal only). By-string <predicts> MetaSound parameter setters on
# sound_component, as extension functions to keep them off the component's API surface.
# Usage: MySound.SetPredicts("Volume", 0.5). Delete file to remove.

@experimental
@doc("Set a float MetaSound parameter by name. Client-predicted; the server authoritatively writes and replicates the value.")
(Component:sound_component).SetPredicts<epic_internal><native>(PropertyName:string, NewValue:float)<predicts><transacts>:void

@experimental
@doc("Set an int MetaSound parameter by name. Client-predicted; the server authoritatively writes and replicates the value.")
(Component:sound_component).SetPredicts<epic_internal><native>(PropertyName:string, NewValue:int)<predicts><transacts>:void

@experimental
@doc("Set a logic MetaSound parameter by name. Client-predicted; the server authoritatively writes and replicates the value.")
(Component:sound_component).SetPredicts<epic_internal><native>(PropertyName:string, NewValue:logic)<predicts><transacts>:void
