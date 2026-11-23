// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

UDisplayClusterConfigurationClusterNode* UDisplayClusterConfiguratorEditorSubsystem::AddClusterNode(UDisplayClusterBlueprint* Blueprint, const FString& NodeId, const FString& Host)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("AddClusterNode is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::RemoveClusterNode(UDisplayClusterBlueprint* Blueprint, const FString& NodeId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RemoveClusterNode is not implemented yet"));
}

UDisplayClusterConfigurationClusterNode* UDisplayClusterConfiguratorEditorSubsystem::RenameClusterNode(UDisplayClusterBlueprint* Blueprint, const FString& NodeId, const FString& NewNodeId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RenameClusterNode is not implemented yet"));
	return {};
}

UDisplayClusterConfigurationClusterNode* UDisplayClusterConfiguratorEditorSubsystem::DuplicateClusterNode(UDisplayClusterBlueprint* Blueprint, const FString& NodeId, const FString& NewNodeId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("DuplicateClusterNode is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::SetPrimaryNode(UDisplayClusterBlueprint* Blueprint, const FString& NodeId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetPrimaryNode is not implemented yet"));
}

UDisplayClusterConfigurationViewport* UDisplayClusterConfiguratorEditorSubsystem::AddViewport(UDisplayClusterBlueprint* Blueprint, const FString& NodeId, const FString& ViewportId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("AddViewport is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::RemoveViewport(UDisplayClusterBlueprint* Blueprint, const FString& ViewportId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RemoveViewport is not implemented yet"));
}

UDisplayClusterConfigurationViewport* UDisplayClusterConfiguratorEditorSubsystem::RenameViewport(UDisplayClusterBlueprint* Blueprint, const FString& ViewportId, const FString& NewViewportId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RenameViewport is not implemented yet"));
	return {};
}

UDisplayClusterConfigurationViewport* UDisplayClusterConfiguratorEditorSubsystem::MoveViewport(UDisplayClusterBlueprint* Blueprint, const FString& ViewportId, const FString& NewNodeId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("MoveViewport is not implemented yet"));
	return {};
}

UDisplayClusterConfigurationViewport* UDisplayClusterConfiguratorEditorSubsystem::GetViewport(UDisplayClusterBlueprint* Blueprint, const FString& ViewportId)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetViewport is not implemented yet"));
	return {};
}

TArray<FString> UDisplayClusterConfiguratorEditorSubsystem::GetHosts(UDisplayClusterBlueprint* Blueprint)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetHosts is not implemented yet"));
	return {};
}

UDisplayClusterConfigurationHostDisplayData* UDisplayClusterConfiguratorEditorSubsystem::GetHostDisplayData(UDisplayClusterBlueprint* Blueprint, const FString& Host)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetHostDisplayData is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::RenameHost(UDisplayClusterBlueprint* Blueprint, const FString& Host, const FString& NewHost)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RenameHost is not implemented yet"));
}

void UDisplayClusterConfiguratorEditorSubsystem::SetClusterNodeHost(UDisplayClusterBlueprint* Blueprint, const FString& NodeId, const FString& Host)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetClusterNodeHost is not implemented yet"));
}

void UDisplayClusterConfiguratorEditorSubsystem::RemoveHost(UDisplayClusterBlueprint* Blueprint, const FString& Host)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RemoveHost is not implemented yet"));
}
