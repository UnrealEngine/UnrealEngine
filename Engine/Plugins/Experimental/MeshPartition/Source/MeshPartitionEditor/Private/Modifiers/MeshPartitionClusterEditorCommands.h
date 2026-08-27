// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MeshPartition
{
// Adds the MeshPartition cluster/uncluster entries to the level editor actor context menu. Call once tool menus are available.
void RegisterClusterContextMenu();

// Removes the entries added by RegisterClusterContextMenu.
void UnregisterClusterContextMenu();
} // namespace UE::MeshPartition
