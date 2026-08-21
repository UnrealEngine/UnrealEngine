# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/SpatialMath }
using { /Verse.org/Native }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@experimental
@available{MinUploadedAtFNVersion := 4100}
has_dynamics<epic_internal><native> := interface<epic_internal>(has_mesh_part_support):

    @doc("By default, true if any associated physics objects are physically simulated")
    GetDynamic<epic_internal><final><native_callable>()<reads>:logic = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasDynamicsImpl.GetDynamicImpl()
        return false

    @doc("By default, set the dynamic state for all associated physics objects")
    SetDynamic<epic_internal><final><native_callable>(In:logic):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.SetDynamicImpl(In)

    ApplyLinearImpulse<epic_internal><final><native_callable>(LinearImpulse:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.ApplyLinearImpulseImpl(LinearImpulse)

    ApplyAngularImpulse<epic_internal><final><native_callable>(AngularImpulse:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.ApplyAngularImpulseImpl(AngularImpulse)

    GetLinearVelocity<epic_internal><final><native_callable>():vector3 = 
        if: 
            Part := mesh_part[Self]
        then:
            return Part.HasDynamicsImpl.GetLinearVelocityImpl()
        return vector3{Left:=0.0,Up:=0.0,Forward:=0.0}

    SetLinearVelocity<epic_internal><final><native_callable>(LinearVelocity:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.SetLinearVelocityImpl(LinearVelocity)

    GetAngularVelocity<epic_internal><final><native_callable>():vector3 = 
        if: 
            Part := mesh_part[Self]
        then:
            return Part.HasDynamicsImpl.GetAngularVelocityImpl()
        return vector3{Left:=0.0,Up:=0.0,Forward:=0.0}

    SetAngularVelocity<epic_internal><final><native_callable>(AngularVelocity:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.SetAngularVelocityImpl(AngularVelocity)

    ApplyForce<epic_internal><final><native_callable>(Force:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.ApplyForceImpl(Force)

    ApplyTorque<epic_internal><final><native_callable>(Torque:vector3):void = 
        if: 
            Part := mesh_part[Self]
        then:
            Part.HasDynamicsImpl.ApplyTorqueImpl(Torque)

    GetMass<epic_internal><final><native_callable>():float = 
        if: 
            Part := mesh_part[Self]
        then:
            return Part.HasDynamicsImpl.GetMassImpl()
        return 0.0

# Temp workaround for no support for <native> interface members:
@available{MinUploadedAtFNVersion := 4100}
has_dynamics_impl<epic_internal><native><final> := class<epic_internal>():
    GetDynamicImpl<epic_internal><native>()<reads>:logic
    SetDynamicImpl<epic_internal><native>(In:logic):void
    ApplyLinearImpulseImpl<epic_internal><native>(LinearImpulse:vector3):void
    ApplyAngularImpulseImpl<epic_internal><native>(AngularImpulse:vector3):void
    GetLinearVelocityImpl<epic_internal><native>():vector3
    SetLinearVelocityImpl<epic_internal><native>(LinearVelocity:vector3):void
    GetAngularVelocityImpl<epic_internal><native>():vector3
    SetAngularVelocityImpl<epic_internal><native>(AngularVelocity:vector3):void
    ApplyForceImpl<epic_internal><native>(Force:vector3):void
    ApplyTorqueImpl<epic_internal><native>(Torque:vector3):void
    GetMassImpl<epic_internal><native>():float

    @replicated("RepNotify")
    var IsDynamicInternal<private><native>:logic = false
    OnRep_IsDynamicInternal<private><native>():void
