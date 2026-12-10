# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SpatialMath }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# PLEASE NOTE: Everything here is <epic_internal> forever. 
# These are all UE-ism's that will probably never get approved. Anything here can (and probably eventually will) disappear as non-UE-ism versions get metaverse approved equivalents. 
# Mainly here to unblock Coro as we figure out metaverse approved equivalents



# Equivalent of UE's ESleepType
@available{MinUploadedAtFNVersion := 4100}
ue_phys_sleep_type<epic_internal><native> := enum<open>:
    MaterialSleep # Physics material determines sleep threshold
	NeverSleep # Never falls asleep

# Additional <epic_internal> UE-ism's for collision_material
# Intentionally doesn't inherit from collision_material in order to keep the public Verse API clean. 
# Note: Please do not create a mesh_part with multiple shapes that differ in their ue_collision_material values. 
@available{MinUploadedAtFNVersion := 4100}
@replicatable
ue_collision_material<epic_internal><native> := struct<epic_internal><predicts>(): 
    # From collision_material. Note: May have to change 
    StaticFriction<native>:float = 0.5
    DynamicFriction<native>:float = 0.5
    Restitution<native>:float = 0.5
    # Additional UE-ism's
    FrictionCombineMode<native>:ue_phys_mat_combine_mode = ue_phys_mat_combine_mode.EAvg
    RestitutionCombineMode<native>:ue_phys_mat_combine_mode = ue_phys_mat_combine_mode.EAvg
    SleepCounterThreshold<native>:int = 0
    SleepingAngularThreshold<native>:float = 1.0
    SleepingLinearThreshold<native>:float = 1.0

# UE-ism's mesh_part interface 
@experimental
@available{MinUploadedAtFNVersion := 4100}
has_ue_physics_properties<epic_internal><native> := interface<epic_internal>:

    GetGravityEnabled<native_callable><epic_internal>()<reads>:logic = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetGravityEnabledImpl()
        return false

    @doc("Enables or disables gravity on the physics body and records the change in the resim buffer. Safe to call from a <predicts> context")
    SetGravityEnabled<native_callable><epic_internal>(In:logic)<predicts><transacts>:void =
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetGravityEnabledImpl(In)

    GetGravityGroupIndex<native_callable><epic_internal>()<reads>:int = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetGravityGroupIndexImpl()
        return -1

    SetGravityGroupIndex<native_callable><epic_internal>(In:int):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetGravityGroupIndexImpl(In)

    GetCollisionProfileName<native_callable><epic_internal>()<reads>:string = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetCollisionProfileNameImpl()
        return ""

    SetCollisionProfileName<native_callable><epic_internal>(In:string):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetCollisionProfileNameImpl(In)

    GetSleepType<native_callable><epic_internal>()<reads>:ue_phys_sleep_type = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetSleepTypeImpl()
        return ue_phys_sleep_type.MaterialSleep

    # Not <predicts> today. Clients take the sleep type from replication, and nothing corrects a client-side write
    # until the server's value changes. If predicting this is needed, consider carefully: a rejected prediction
    # needs a rollback that re-derives FVerseRigidBody::SleepTypeOverride from the restored vars.
    SetSleepType<native_callable><epic_internal>(In:ue_phys_sleep_type):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetSleepTypeImpl(In)

    GetLinearEtherDrag<native_callable><epic_internal>()<reads>:float = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetLinearEtherDragImpl()
        return 0.0

    SetLinearEtherDrag<native_callable><epic_internal>(In:float):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetLinearEtherDragImpl(In)

    GetStartAwake<native_callable><epic_internal>()<reads>:logic = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetStartAwakeImpl()
        return true

    SetStartAwake<native_callable><epic_internal>(In:logic):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetStartAwakeImpl(In)

    GetMassOverride<native_callable><epic_internal>()<reads>:float = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetMassOverrideImpl()
        return 1.0

    SetMassOverride<native_callable><epic_internal>(In:float):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetMassOverrideImpl(In)

    GetMaxAngularVelocityDegs<native_callable><epic_internal>()<reads>:float = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetMaxAngularVelocityDegsImpl()
        return 1.0

    SetMaxAngularVelocityDegs<native_callable><epic_internal>(In:float):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetMaxAngularVelocityDegsImpl(In)

    GetOverridesMaxAngularVelocity<native_callable><epic_internal>()<reads>:logic = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetOverridesMaxAngularVelocityImpl()
        return false

    SetOverridesMaxAngularVelocity<native_callable><epic_internal>(In:logic):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetOverridesMaxAngularVelocityImpl(In)

    GetUseCCD<native_callable><epic_internal>()<reads>:logic = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetUseCCDImpl()
        return false

    SetUseCCD<native_callable><epic_internal>(In:logic):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetUseCCDImpl(In)

    SetUE_CollisionMaterial<native_callable><epic_internal>(In:ue_collision_material):void = 
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetUE_CollisionMaterialImpl(In)

    GetUE_CollisionMaterial<native_callable><epic_internal>():ue_collision_material = 
        if:
            Part := mesh_part[Self]
        then:
            return Part.HasUEPhysicsPropertiesImpl.GetUE_CollisionMaterialImpl()
        return ue_collision_material{} # This is why the function isn't <reads>. This is <transacts>

    UpdateMassProperties<native_callable><epic_internal>():void =
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.UpdateMassPropertiesImpl()

    @doc("Teleports the physics body to InTranslation/InRotation and records the change in the resim buffer. Safe to call from a <predicts> context. Resets linear and angular velocity")
    SetPhysicsTransform<native_callable><epic_internal>(InTranslation:vector3, InRotation:rotation)<predicts><transacts>:void =
        if:
            Part := mesh_part[Self]
        then:
            Part.HasUEPhysicsPropertiesImpl.SetPhysicsTransformImpl(InTranslation, InRotation)

# Temp workaround for no support for <native> interface members:
@available{MinUploadedAtFNVersion := 4100}
has_ue_physics_properties_impl<epic_internal><native> := class<final><predicts>():
    # The mesh_part that owns this impl, set by mesh_part's field initializer with InitializerSelf(mesh_part)
    @allow_self_reference
    @experimental
    Owner<native><epic_internal>:mesh_part

    GetGravityEnabledImpl<epic_internal><native>()<reads>:logic
    SetGravityEnabledImpl<epic_internal><native>(In:logic)<predicts><transacts>:void
    GetGravityGroupIndexImpl<epic_internal><native>()<reads>:int
    SetGravityGroupIndexImpl<epic_internal><native>(In:int):void
    GetCollisionProfileNameImpl<epic_internal><native>()<reads>:string
    SetCollisionProfileNameImpl<epic_internal><native>(In:string):void
    GetSleepTypeImpl<epic_internal><native>()<reads>:ue_phys_sleep_type
    SetSleepTypeImpl<epic_internal><native>(In:ue_phys_sleep_type):void
    GetLinearEtherDragImpl<epic_internal><native>()<reads>:float
    SetLinearEtherDragImpl<epic_internal><native>(In:float):void
    GetStartAwakeImpl<epic_internal><native>()<reads>:logic
    SetStartAwakeImpl<epic_internal><native>(In:logic):void
    GetMassOverrideImpl<epic_internal><native>()<reads>:float
    SetMassOverrideImpl<epic_internal><native>(In:float):void
    GetMaxAngularVelocityDegsImpl<epic_internal><native>()<reads>:float
    SetMaxAngularVelocityDegsImpl<epic_internal><native>( In:float):void
    GetOverridesMaxAngularVelocityImpl<epic_internal><native>()<reads>:logic
    SetOverridesMaxAngularVelocityImpl<epic_internal><native>(In:logic):void
    GetUseCCDImpl<epic_internal><native>()<reads>:logic
    SetUseCCDImpl<epic_internal><native>(In:logic):void
    GetUE_CollisionMaterialImpl<epic_internal><native>():ue_collision_material
    SetUE_CollisionMaterialImpl<epic_internal><native>(In:ue_collision_material):void
    UpdateMassPropertiesImpl<epic_internal><native>():void
    SetPhysicsTransformImpl<epic_internal><native>(InTranslation:vector3, InRotation:rotation)<predicts><transacts>:void

    @replicated("RepNotify")
    var GravityEnabledInternal<private><native>:logic = false
    OnRep_GravityEnabledInternal<private><native>():void

    @replicated("RepNotify")
    var GravityGroupIndexInternal<private><native>:int = 0
    OnRep_GravityGroupIndexInternal<private><native>():void

    @replicated("RepNotify")
    var CollisionProfileNameInternal<private><native>:string = ""
    OnRep_CollisionProfileNameInternal<private><native>():void

    @replicated("RepNotify")
    var SleepTypeInternal<private><native>:ue_phys_sleep_type = ue_phys_sleep_type.MaterialSleep
    OnRep_SleepTypeInternal<private><native>():void

    # Set once SetSleepType ran, so an explicit value wins over the body's default sleep type
    @replicated("RepNotify")
    var SleepTypeSetInternal<private><native>:logic = false
    OnRep_SleepTypeSetInternal<private><native>():void

    @replicated("RepNotify")
    var LinearEtherDragInternal<private><native>:float = 0.0
    OnRep_LinearEtherDragInternal<private><native>():void

    @replicated("RepNotify")
    var StartAwakeInternal<private><native>:logic = false
    OnRep_StartAwakeInternal<private><native>():void
 
    @replicated("RepNotify")
    var MassOverrideInternal<private><native>:float = 0.0
    OnRep_MassOverrideInternal<private><native>():void

    @replicated("RepNotify")
    var MaxAngularVelocityDegsInternal<private><native>:float = 0.0
    OnRep_MaxAngularVelocityDegsInternal<private><native>():void

    @replicated("RepNotify")
    var OverridesMaxAngularVelocityInternal<private><native>:logic = false
    OnRep_OverridesMaxAngularVelocityInternal<private><native>():void

    @replicated("RepNotify")
    var UseCCDInternal<private><native>:logic = false
    OnRep_UseCCDInternal<private><native>():void

    @replicated("RepNotify")
    var UE_CollisionMaterialInternal<private><native>:ue_collision_material = ue_collision_material{}
    OnRep_UE_CollisionMaterialInternal<private><native>():void

# Equivalent of UE's FChaosPhysicsMaterial::ECombineMode
@available{MinUploadedAtFNVersion := 4100}
ue_phys_mat_combine_mode<epic_internal><native> := enum<open>:
	EAvg
	EMin
	EMultiply
	EMax
