# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@deprecated{Message := "Use `CollisionChannels` and `CollisionProfiles` from `RigidPhysicsCore` instead."}
SceneGraph<public> := module:

    @deprecated{Message := "Use `CollisionChannels` from `RigidPhysicsCore` instead."}
    collision_channels<public> := module {}

    @deprecated{Message := "Use `CollisionProfiles` from `RigidPhysicsCore` instead."}
    collision_profiles<public> := module {}