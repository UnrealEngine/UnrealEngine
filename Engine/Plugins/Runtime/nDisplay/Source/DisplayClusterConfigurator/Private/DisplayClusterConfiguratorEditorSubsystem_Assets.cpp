// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

void UDisplayClusterConfiguratorEditorSubsystem::ExportConfig(UDisplayClusterBlueprint* Blueprint, const FString& FilePath)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ExportConfig is not implemented yet"));
}

FString UDisplayClusterConfiguratorEditorSubsystem::ExportConfigToString(UDisplayClusterBlueprint* Blueprint)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ExportConfigToString is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::ReimportConfig(UDisplayClusterBlueprint* Blueprint, const FString& FilePath)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ReimportConfig is not implemented yet"));
}

TArray<FDisplayClusterConfigValidationMessage> UDisplayClusterConfiguratorEditorSubsystem::ValidateConfig(UDisplayClusterBlueprint* Blueprint)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ValidateConfig is not implemented yet"));
	return {};
}

TArray<FString> UDisplayClusterConfiguratorEditorSubsystem::ImportMPCDI(UDisplayClusterBlueprint* Blueprint, const FString& FilePath, const FDisplayClusterMPCDIImportOptions& Options)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ImportMPCDI is not implemented yet"));
	return {};
}

TArray<FDisplayClusterMPCDIRegion> UDisplayClusterConfiguratorEditorSubsystem::GetMPCDIRegions(const FString& FilePath)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetMPCDIRegions is not implemented yet"));
	return {};
}
