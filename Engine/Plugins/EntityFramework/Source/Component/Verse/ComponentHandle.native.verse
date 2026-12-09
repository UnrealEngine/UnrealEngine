# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4300}
GetComponent_Internal<epic_internal><native>(Component:t where t:subtype(component))<reads><decides>:t

@doc("Refers to a component of type `t` without granting access to it.")
@available{MinUploadedAtFNVersion := 4300}
component_handle<public>(t:subtype(component)) := class<computes><epic_internal>(entity_handle):

    @doc("Returns the component this handle refers to. Fails if it is unset or not accessible.")
    GetComponent<public>()<reads><decides>:t = GetComponent_Internal[Component?]

    Component<epic_internal>:?t = false
