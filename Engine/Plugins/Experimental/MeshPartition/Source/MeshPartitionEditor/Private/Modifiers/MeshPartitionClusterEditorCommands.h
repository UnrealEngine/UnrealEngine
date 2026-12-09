// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::MeshPartition
{
// Adds the MeshPartition cluster/uncluster entries to the level editor actor context menu. Call once tool menus are available.
void RegisterClusterContextMenu();

// Removes the entries added by RegisterClusterContextMenu.
void UnregisterClusterContextMenu();
} // namespace UE::MeshPartition
