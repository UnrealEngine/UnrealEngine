# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4400}
@doc("A baked set of static mesh instances rendered and collided as a unit by a `mesh_component`.")
@predicts_compatible
packed_mesh<native><epic_internal> := class<computes><final><epic_internal>(mesh) {}
