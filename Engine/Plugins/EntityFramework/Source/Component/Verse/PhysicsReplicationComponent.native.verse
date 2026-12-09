# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("The component responsible for managing Networked Physics Replication for entities.")

############################
# Entity Networked Physics Replication 
############################
vector_quantization<epic_internal><native> := enum<open>:
    RoundWholeNumber
    RoundOneDecimal
    RoundTwoDecimals

rotator_quantization<epic_internal><native> := enum<open>:
    ShortComponents
    ByteComponents

@replicatable
VerseRepMovement<epic_internal><native>:= struct
{
    LinearVelocity<native>:vector3 = vector3{}
	AngularVelocity<native>:vector3 = vector3{}
	Location<native>:vector3 = vector3{}
	Rotation<native>:rotation = IdentityRotation()
	Acceleration<native>:vector3 = vector3{}
	bSimulatedPhysicSleep<native>:logic = false
	bRepPhysics<native>:logic = true
	bRepAcceleration<native>:logic = true
	ServerFrame<native>:int = 0
	ServerPhysicsHandle<native>:int  = 0
	LocationQuantizationLevel<native>:vector_quantization = vector_quantization.RoundTwoDecimals
	VelocityQuantizationLevel<native>:vector_quantization = vector_quantization.RoundTwoDecimals
	RotationQuantizationLevel<native>:rotator_quantization = rotator_quantization.ShortComponents
	TeleportSeq<native>:int = 0
}

@hide_in_editor
physics_replication_component<native><epic_internal> := class<epic_internal><final_super>(component):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void

    @replicated("RepNotify")
    var VerseReplicatedMovement<epic_internal><native>:VerseRepMovement = VerseRepMovement{}
    OnRep_VerseReplicatedMovement<private><native>():void

    # Local scale of the entity. VerseRepMovement has no scale and transform_component replication is
    # disabled while dynamic, so without this a scale change on a dynamic body never reaches clients.
    @replicated("RepNotify")
    var ReplicatedScale<epic_internal><native>:vector3 = vector3{Forward:=1.0, Left:=1.0, Up:=1.0}
    OnRep_ReplicatedScale<private><native>():void

    # True while dynamic. When false, transform_component replication owns scale and ReplicatedScale is ignored.
    @replicated("RepNotify")
    var bReplicatedScaleValid<epic_internal><native>:logic = false
    OnRep_bReplicatedScaleValid<private><native>():void

############################
# Entity Networked Physics Replication 
############################