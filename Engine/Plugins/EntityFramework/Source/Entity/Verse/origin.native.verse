# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Interface to provide alternative origin to an entity which is defaulted to its parent. See `transform_component`")
origin<native><public> := interface<epic_internal>:
    
    GetTransform<public><native_callable>()<transacts>:transform

@doc("class to provide alternative origin to the 'transform_component' as an entity")
entity_origin<native><public> := class<final>(origin):
    @editable
    @replicated("RepNotify")
    Entity<native><public>:entity

    OnRep_Entity<native><epic_internal>():void

    #in case the entity origin is not replicated on the client, we can use this to update the entity.
    @replicated("RepNotify")
    @transient
    var EntityOriginTransform<native><epic_internal>:transform = transform {}

    OnRep_EntityOriginTransform<native><epic_internal>():void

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
