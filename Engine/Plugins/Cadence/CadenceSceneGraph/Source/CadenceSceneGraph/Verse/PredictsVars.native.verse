# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("Marks one <predicts> var of Object for replication after a write. Writes mark the var themselves, so this does nothing a write has not done. Does nothing on clients. Logs a warning, once, if VarName is not a <predicts> var of Object.")
@deprecated{Message := "Writes to <predicts> vars mark them dirty themselves; remove the call."}
MarkPredictsVarDirty<epic_internal><native>(Object:any, VarName:string)<transacts><predicts>:void

@doc("Marks every <predicts> var of Object for replication. Writes mark their var themselves, so this does nothing a write has not done. Does nothing on clients.")
@deprecated{Message := "Writes to <predicts> vars mark them dirty themselves; remove the call."}
MarkPredictsVarsDirty<epic_internal><native>(Object:any)<transacts><predicts>:void

@doc("Logs Message with the world, PIE instance, net mode, Cadence frame and whether the frame is being resimulated. Temporary, for testing <predicts> stepping.")
LogPredicts<epic_internal><native>(Source:component, Message:string)<predicts>:void
