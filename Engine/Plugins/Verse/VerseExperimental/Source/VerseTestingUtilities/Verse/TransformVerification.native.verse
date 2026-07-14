# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@doc("Suspends until the transform update completes or the timeout elapses. Returns true on success, false if the move did not complete in time.")
(InEntity:entity).WaitForGlobalTransform<native><epic_internal>(Agent:agent, NewGlobalTransform:transform, ?Timeout:float)<suspends>:logic

@doc("Suspends until the transform update completes or the timeout elapses. Returns true on success, false if the move did not complete in time.")
(InEntity:entity).WaitForLocalTransform<native><epic_internal>(Agent:agent, NewLocalTransform:transform, ?Timeout:float)<suspends>:logic