// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterConfiguratorEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

TArray<FString> UDisplayClusterConfiguratorEditorSubsystem::GetStageConfigOverrides(ADisplayClusterRootActor* RootActor)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetStageConfigOverrides is not implemented yet"));
	return {};
}

void UDisplayClusterConfiguratorEditorSubsystem::ResetStageConfigToAsset(ADisplayClusterRootActor* RootActor, const TArray<FString>& PropertyPaths)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ResetStageConfigToAsset is not implemented yet"));
}

TArray<FName> UDisplayClusterConfiguratorEditorSubsystem::GetUpscalerMethods()
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetUpscalerMethods is not implemented yet"));
	return {};
}
