# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Interface to provide alternative origin to an entity which is defaulted to its parent. See `transform_component`")
origin<native><public> := interface<epic_internal>:
    
    GetTransform<public><native_callable>()<transacts>:transform

@doc("Interface to provide an origin_proxy")
origin_proxy_provider<native><epic_internal> := interface<epic_internal>:

    GetOrCreateOriginProxy<epic_internal><native_callable>(Follower:entity)<transacts>:origin_proxy

@doc("Internal class for origin replication.")
origin_proxy<epic_internal><native> := class<epic_internal>():
    @replicated("RepNotify")
    @transient
    var FallbackTransform<native><epic_internal>:transform = transform {}

    OnRep_FallbackTransform<native><epic_internal>():void

@doc("Internal class for entity based origin replication")
entity_origin_proxy<native><epic_internal> := class<final>(origin, origin_proxy):
    @replicated("RepNotify")
    Entity<native><epic_internal>:entity

    OnRep_Entity<native><epic_internal>():void

    GetTransform<override>()<transacts>:transform = Entity.GetGlobalTransform()

# Deprecated from 4400: entity is an origin. Still required by projects uploaded before 4400.
@doc("class to provide alternative origin to the 'transform_component' as an entity")
entity_origin<native><public> := class<final>(origin, origin_proxy):
    @editable
    @replicated("RepNotify")
    Entity<native><public>:entity

    OnRep_Entity<native><epic_internal>():void

    GetTransform<override>()<transacts>:transform = Entity.GetGlobalTransform()

@replicatable
@import_as("/Script/Entity.FActorOriginData")
actor_data<native><epic_internal> := struct<concrete> {}    # Internal structure is opaque
    
@doc("class to provide alternative origin to the 'transform_component' as an actor. This class should never be public and is intended for internal use only.")
@hide_in_editor
actor_origin<native><epic_internal> := class(origin):
    @editable
    @replicated("RepNotify")
    ActorData<native><epic_internal>:actor_data
    
    OnRep_ActorData<native>():void
    
    GetTransform<native><override>()<transacts>:transform

@doc("Used to attach entities to a socket on an actor.")
@experimental
@hide_in_editor
socket_origin<native><epic_internal> := class(actor_origin) :
    @editable
    @replicated("")
    var SocketName<native><public>:string
