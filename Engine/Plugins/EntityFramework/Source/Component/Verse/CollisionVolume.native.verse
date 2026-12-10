# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("{
}Collision Volumes represent the collision shapes of meshes. They can be detected {
}by Overlap and Sweep queries and generate collisions in the physics simulation.")
collision_volume<public><native> := class<abstract><predicts>():

    @doc("Enable/disable collision on this volume.")
    var Collidable<public><getter(GetCollidable)><setter(SetCollidable)>:logic = external{}

    @doc("Enable/disable spatial queries against this volume.")
    var Queryable<public><getter(GetQueryable)><setter(SetQueryable)>:logic = external{}

    @doc("Get the transform of this volume in the space of its owner (usually a component on an entity)")
    GetLocalTransform<public>()<transacts>:transform = 
        LocalTransformInternal

    @doc("Set the transform of this volume in the space of its owner (usually a component on an entity)")
    SetLocalTransform<public>(NewLocalTransform:transform)<transacts>:void = 
        set LocalTransformInternal = NewLocalTransform
        OnLocalTransformModified()

    # [LATER]
    #var TagContainer:tag_container

    # Begin Collidable implementation
    #CollidableToolTip<private><localizes>:message = "Enable/disable collision on this volume."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := CollidableToolTip
    @display_name("Collidable")
    @replicated("RepNotify")
    var CollidableInternal<native>:logic = true
    GetCollidable(:accessor)<transacts>:logic = 
        CollidableInternal
    SetCollidable(:accessor, NewCollidable:logic)<transacts>:void = 
        set CollidableInternal = NewCollidable
        OnCollidableModified()
    OnRep_CollidableInternal()<transacts>:void = 
        OnCollidableModified()
    OnCollidableModified<native>()<transacts>:void
    # End Collidable implementation

    # Begin Queryable implementation
    #QueryableToolTip<private><localizes>:message = "Enable/disable spatial queries against this volume."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := QueryableToolTip
    @display_name("Queryable")
    @replicated("RepNotify")
    var QueryableInternal<native>:logic = true
    GetQueryable(:accessor)<transacts>:logic = 
        QueryableInternal
    SetQueryable(:accessor, NewQueryable:logic)<transacts>:void = 
        set QueryableInternal = NewQueryable
        OnQueryableModified()
    OnRep_QueryableInternal()<transacts>:void =
        OnQueryableModified()
    OnQueryableModified<native>()<transacts>:void
    # End Queryable implementation

    # Begin LocalTransform implementation
    #LocalTransformToolTip<private><localizes>:message = "The transform of this volume relative to its owner."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := LocalTransformToolTip
    @display_name("RepNotify=OnRep_LocalTransform")
    @replicated("RepNotify")
    var LocalTransformInternal<native>:transform = transform{}
    OnRep_LocalTransformInternal()<transacts>:void = 
        OnLocalTransformModified()
    OnLocalTransformModified<native>()<transacts>:void
    # End LocalTransform implementation


@doc("{
}Base class for collision_volumes that consist of a single volume with a single {
}collision_profile and collision_material for the whole volume. This covers most {
}volume types used in queries and physics, except compound types like a mesh. {
}A query will always return an element rather than a general volume. For example {
}when colliding with a mesh, the element will be a collision_triangle, which is a {
}collision_element and has a single material, rather than a collision_triangle_mesh, {
}which is not an element and has a material palette.")
collision_element<public><native> := class<abstract><predicts>(collision_volume):

    @doc("The collision_profile for this volume.")
    var CollisionProfile<public><getter(GetCollisionProfile)><setter(SetCollisionProfile)>:collision_profile = external{}

    # [LATER]
    #var CollisionMaterial:collision_material

    # Begin CollisionProfile implementation
    #CollisionProfileToolTip<private><localizes>:message = "The collision_profile for this volume."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := CollisionProfileToolTip
    @display_name("CollisionProfile")
    @replicated("RepNotify")
    var CollisionProfileInternal<internal><native>:collision_profile = CollisionProfiles.StationaryBlockAll
    GetCollisionProfile(:accessor)<transacts>:collision_profile = 
        CollisionProfileInternal
    SetCollisionProfile(:accessor, NewCollisionProfile:collision_profile)<transacts>:void = 
        set CollisionProfileInternal = NewCollisionProfile
        OnCollisionProfileModified()
    OnRep_CollisionProfileInternal()<transacts>:void =
        OnCollisionProfileModified()
    OnCollisionProfileModified<native>()<transacts>:void
    # End CollisionProfile implementation


@doc("{
}A collision capsule aligned along the Up axis of its local transform. The center of {
}the capsule is at the origin of its local transform.")
collision_capsule<public><native> := class(collision_element):
    @doc("The radius of the capsule")
    var Radius<public><getter(GetRadius)><setter(SetRadius)>:float = external{}
    
    @doc("The length of the capsule's cylindrical section (distance between the two end cap centers)")
    var Length<public><getter(GetLength)><setter(SetLength)>:float  = external{}

    # Begin Radius implementation
    #RadiusToolTip<private><localizes>:message = "The capsule radius."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := RadiusToolTip
    @display_name("Radius")
    @replicated("RepNotify")
    var RadiusInternal<internal><native>:float = 50.0
    GetRadius(:accessor)<transacts>:float = 
        GetRadiusInternal()
    SetRadius(:accessor, NewRadius:float)<transacts>:void =
        SetRadiusInternal(NewRadius)
    GetRadiusInternal()<transacts>:float = 
        RadiusInternal
    SetRadiusInternal(NewRadius:float)<transacts>:void =
        set RadiusInternal = NewRadius
        OnRadiusModified()
    OnRep_RadiusInternal()<transacts>:void =
        OnRadiusModified()
    OnRadiusModified<native>()<transacts>:void
    # End Radius implementation

    # Begin Length implementation
    #LengthToolTip<private><localizes>:message = "The capsule length."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := LengthToolTip
    @display_name("Length")
    @replicated("RepNotify")
    var LengthInternal<internal><native>:float = 100.0
    GetLength(:accessor)<transacts>:float = 
        GetLengthInternal()
    SetLength(:accessor, NewLength:float)<transacts>:void =
        SetLengthInternal(NewLength)
    GetLengthInternal()<transacts>:float = 
        LengthInternal
    SetLengthInternal(NewLength:float)<transacts>:void =
        set LengthInternal = NewLength
        OnLengthModified()
    OnRep_LengthInternal()<transacts>:void = 
        OnLengthModified()
    OnLengthModified<native>()<transacts>:void
    # End Length implementation


@doc("A collision sphere. The center of the sphere is at the origin of its local transform.")
collision_sphere<public><native> := class<predicts>(collision_element):
    @doc("The radius of the sphere")
    var Radius<public><getter(GetRadius)><setter(SetRadius)>:float = external{}

    # Begin Radius implementation
    #RadiusToolTip<private><localizes>:message = "The sphere radius."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := RadiusToolTip
    @display_name("Radius")
    @replicated("RepNotify")
    var RadiusInternal<internal><native>:float = 50.0
    GetRadius(:accessor)<transacts>:float = 
        GetRadiusInternal()
    SetRadius(:accessor, NewRadius:float)<transacts>:void =
        SetRadiusInternal(NewRadius)
    GetRadiusInternal()<transacts>:float = 
        RadiusInternal
    SetRadiusInternal(NewRadius:float)<transacts>:void =
        set RadiusInternal = NewRadius
        OnRadiusModified()
    OnRep_RadiusInternal()<transacts>:void =
        OnRadiusModified()
    OnRadiusModified<native>()<transacts>:void
    # End Radius implementation


@doc("A collision volume with no size, at the origin of its local transform.")
collision_point<public><native> := class<concrete>(collision_element) {}


@doc("{
}A collision box, aligned with the axes of its local transform. The center of the box {
}is at the origin of its local transform.")
collision_box<public><native> := class(collision_element):
    @doc("Half the size of the box along each axis")
    var Extents<public><getter(GetExtents)><setter(SetExtents)>:vector3

    # Begin Extents implementation
    #ExtentsToolTip<private><localizes>:message = "The box extents (half the size)."
    @editable:
        EditorIgnoreAccessSpecifiers := true
    #    ToolTip := ExtentsToolTip
    @display_name("Extents")
    @replicated("RepNotify")
    var ExtentsInternal<native>:vector3 = vector3{Forward:=100.0, Left:=100.0, Up:=100.0}
    GetExtents(:accessor)<transacts>:vector3 = 
        ExtentsInternal
    GetExtents(:accessor, MemberName:[]char)<transacts>:float = 
        case(MemberName):
            "Forward" => return ExtentsInternal.Forward
            "Left" => return ExtentsInternal.Left
            "Up" => return ExtentsInternal.Up
            _ => return 0.0
    SetExtents(:accessor, NewExtents:vector3)<transacts>:void =
        set ExtentsInternal = NewExtents
        OnExtentsModified()
    SetExtents(:accessor, MemberName:[]char, NewExtent:float)<transacts>:void =
        case(MemberName):
            "Forward" => set ExtentsInternal = vector3{Forward:=NewExtent, Left:=ExtentsInternal.Left, Up:=ExtentsInternal.Up}
            "Left" => set ExtentsInternal = vector3{Forward:=ExtentsInternal.Forward, Left:=NewExtent, Up:=ExtentsInternal.Up}
            "Up" => set ExtentsInternal = vector3{Forward:=ExtentsInternal.Forward, Left:=ExtentsInternal.Left, Up:=NewExtent}
            _ => {}
        OnExtentsModified()
    OnRep_ExtentsInternal()<transacts>:void = 
        OnExtentsModified()
    OnExtentsModified<native>()<transacts>:void
    # End Extents implementation

# A dummy volume to use in query results (overlap_hit, sweep_hit) until we have a
# volume class for all shape types. Currently missing are: triangle mesh, heightfield,
# and convex hull. E.g., if a user runs a sweep that hits a triangle in a heightfield
# they will be given an collision_volume_internal as TargetVolume in their sweep_hit. That
# TargetVolume will not be downcast-able to any publicly known type.
collision_volume_internal<epic_internal><native> := class<epic_internal><concrete>(collision_element) {}
