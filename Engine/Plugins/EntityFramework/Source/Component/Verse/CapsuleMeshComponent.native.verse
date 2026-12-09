# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Procedural capsule geometry.")
@experimental
capsule_mesh_component<native><epic_internal> := class<final_super><epic_internal>(mesh_component):

    OnInitializedInternal<native><override>():void

    @doc("Radius of the capsule in centimeters.")
    var Radius<epic_internal><getter(GetRadius)><setter(SetRadius)>:float = external{}
    GetRadius<private><native>(:accessor)<transacts>:float
    SetRadius<private><native>(:accessor, InRadius:float)<transacts>:void

    @doc("Length of the cylindrical mid-section in centimeters.")
    var Height<epic_internal><getter(GetHeight)><setter(SetHeight)>:float = external{}
    GetHeight<private><native>(:accessor)<transacts>:float
    SetHeight<private><native>(:accessor, InHeight:float)<transacts>:void

    @doc("Sets `Radius` and `Height` together.")
    SetSize<epic_internal><native>(InRadius:float, InHeight:float)<transacts>:void

    @doc("Translation applied to the capsule in the component's local space, in centimeters.")
    var Offset<epic_internal><getter(GetOffset)><setter(SetOffset)>:vector3 = external{}

    # Radius internals
    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Radius of the capsule in centimeters, measured around the local Z axis.")
    @display_name("Radius")
    @replicated("RepNotify")
    var _Radius<private><native>:float = 34.0
    OnRep__Radius<private><native>():void

    # Height internals
    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Length of the cylindrical section in centimeters, excluding the hemispherical caps.")
    @display_name("Height")
    @replicated("RepNotify")
    var _Height<private><native>:float = 100.0
    OnRep__Height<private><native>():void

    # Offset internals
    @editable{EditorIgnoreAccessSpecifiers := true}
    @tool_tip("Translation applied to the capsule in local space, in centimeters.")
    @display_name("Offset")
    @replicated("RepNotify")
    var _Offset<private><native>:vector3 = vector3{}
    GetOffset<private>(:accessor)<transacts>:vector3 =
        _Offset
    GetOffset<private>(:accessor, MemberName:[]char)<transacts>:float =
        case(MemberName):
            "Forward" => return _Offset.Forward
            "Left" => return _Offset.Left
            "Up" => return _Offset.Up
            _ => return 0.0
    SetOffset<private>(:accessor, InOffset:vector3)<transacts>:void =
        set _Offset = InOffset
        OnOffsetModified()
    SetOffset<private>(:accessor, MemberName:[]char, InValue:float)<transacts>:void =
        case(MemberName):
            "Forward" => set _Offset = vector3{Forward:=InValue, Left:=_Offset.Left, Up:=_Offset.Up}
            "Left" => set _Offset = vector3{Forward:=_Offset.Forward, Left:=InValue, Up:=_Offset.Up}
            "Up" => set _Offset = vector3{Forward:=_Offset.Forward, Left:=_Offset.Left, Up:=InValue}
            _ => {}
        OnOffsetModified()
    OnRep__Offset<private><native>():void
    OnOffsetModified<private><native>()<transacts>:void
