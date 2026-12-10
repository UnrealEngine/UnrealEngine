# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@doc("Suspends until the transform update completes or the timeout elapses. Returns true on success, false if the move did not complete in time.")
(InEntity:entity).WaitForGlobalTransform<native><epic_internal>(Agent:agent, NewGlobalTransform:transform, ?Timeout:float)<suspends>:logic

@doc("Suspends until the transform update completes or the timeout elapses. Returns true on success, false if the move did not complete in time.")
(InEntity:entity).WaitForLocalTransform<native><epic_internal>(Agent:agent, NewLocalTransform:transform, ?Timeout:float)<suspends>:logic

@doc("Suspends until the character's pawn is within PositionTolerance of ExpectedPosition and RotationTolerance of ExpectedRotation, and its physics has settled (stopped moving, grounded), or the timeout elapses.{
}Returns true on success, false on timeout. Player characters only.")
(Agent:agent).WaitForTeleportTo<native><epic_internal>(
    ExpectedPosition:vector3,
    ExpectedRotation:rotation,
    PositionTolerance:float,
    RotationToleranceDegrees:float,
    IgnoreUp:logic,
    VelocityTolerance:float,
    Timeout:float)<suspends>:logic
