# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4300}
GetEntity_Internal<epic_internal><native>(Entity:entity)<reads><decides>:entity

# Handle classes are not <native> so VM2 can back them with VCells.
# No GetAccessibleEntity yet: an objectless end has no entity, and fabricating one breaks transactional callers (3512).
@doc("Refers to an entity without granting access to it.")
@available{MinUploadedAtFNVersion := 4300}
entity_handle<public> := class<computes><epic_internal>:

    @doc("Returns the entity this handle refers to. Fails if the entity is not accessible.")
    GetEntity<public>()<reads><decides>:entity = GetEntity_Internal[Entity?]

    # Unset when it refers to no object at all
    Entity<epic_internal>:?entity = false

@doc("Returns a handle that refers to the `Target` entity.")
@available{MinUploadedAtFNVersion := 4420}
MakeEntityHandle<constructor><public>(Target:entity)<computes> := entity_handle:
    Entity := option{Target}
