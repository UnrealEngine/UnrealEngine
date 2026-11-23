// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

void UDisplayClusterConfiguratorEditorSubsystem::ConfigureMediaTiles(UDisplayClusterBlueprint* Blueprint, const FDisplayClusterMediaTileSetup& Setup)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ConfigureMediaTiles is not implemented yet"));
}

int32 UDisplayClusterConfiguratorEditorSubsystem::InitializeMediaObjects(UDisplayClusterBlueprint* Blueprint)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("InitializeMediaObjects is not implemented yet"));
	return {};
}
