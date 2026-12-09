# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Positions an entity at a named bone or socket on another entity's mesh.{
     }Assign this as the `Origin` of a `transform_component` to have an entity follow a socket/bone.")
@experimental
@available{MinUploadedAtFNVersion := 4200}
presentation_origin<native><epic_internal> := class(origin):
    @replicated("")
    SocketName<native><epic_internal>:string

    # Replicated reference to the entity owning the skeletal mesh_component.
	# Needed as the target component can be placed within another entity, 
	# preventing to retrieve the source mesh_component
    @replicated("")
    var MeshEntity<native><epic_internal>:?entity = false

    GetTransform<override><native>()<transacts>:transform


@doc("Resolves `SocketName` against `Mesh` and returns a `presentation_origin` that follows that bone/socket.")
@experimental
@available{MinUploadedAtFNVersion := 4200}
FindPresentationOrigin<epic_internal><native>(Mesh:mesh_component, SocketName:string)<reads><decides>:presentation_origin