# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("Marks one <predicts> var of Object for replication after a write. Temporary until writes mark it themselves. Does nothing on clients. Logs a warning, once, if VarName is not a <predicts> var of Object.")
MarkPredictsVarDirty<epic_internal><native>(Object:any, VarName:string)<transacts><predicts>:void

@doc("Marks every <predicts> var of Object for replication. Temporary until writes mark them themselves. Does nothing on clients.")
MarkPredictsVarsDirty<epic_internal><native>(Object:any)<transacts><predicts>:void

@doc("Logs Message with the world, PIE instance, net mode, Cadence frame and whether the frame is being resimulated. Temporary, for testing <predicts> stepping.")
LogPredicts<epic_internal><native>(Source:component, Message:string)<predicts>:void
