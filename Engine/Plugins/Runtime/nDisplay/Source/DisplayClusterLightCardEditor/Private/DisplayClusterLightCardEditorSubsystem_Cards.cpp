// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterLightCardEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

ADisplayClusterLightCardActor* UDisplayClusterLightCardEditorSubsystem::SpawnLightCard(ADisplayClusterRootActor* RootActor, const FDisplayClusterPositionalParams& Position, EDisplayClusterLightCardType Type, UDisplayClusterLightCardTemplate* Template)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SpawnLightCard is not implemented yet"));
	return {};
}

ADisplayClusterChromakeyCardActor* UDisplayClusterLightCardEditorSubsystem::SpawnChromakeyCard(ADisplayClusterRootActor* RootActor, const FDisplayClusterPositionalParams& Position, const TArray<FString>& ICVFXCameras)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SpawnChromakeyCard is not implemented yet"));
	return {};
}

EDisplayClusterLightCardType UDisplayClusterLightCardEditorSubsystem::GetLightCardType(ADisplayClusterLightCardActor* LightCard)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetLightCardType is not implemented yet"));
	return {};
}

void UDisplayClusterLightCardEditorSubsystem::SetLightCardType(ADisplayClusterLightCardActor* LightCard, EDisplayClusterLightCardType Type)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetLightCardType is not implemented yet"));
}

void UDisplayClusterLightCardEditorSubsystem::AddLightCardToStage(ADisplayClusterLightCardActor* LightCard, ADisplayClusterRootActor* RootActor)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("AddLightCardToStage is not implemented yet"));
}

void UDisplayClusterLightCardEditorSubsystem::RemoveLightCardFromStage(ADisplayClusterLightCardActor* LightCard)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RemoveLightCardFromStage is not implemented yet"));
}

FDisplayClusterPositionalParams UDisplayClusterLightCardEditorSubsystem::GetLightCardPosition(ADisplayClusterLightCardActor* LightCard)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetLightCardPosition is not implemented yet"));
	return {};
}

void UDisplayClusterLightCardEditorSubsystem::SetLightCardPosition(ADisplayClusterLightCardActor* LightCard, const FDisplayClusterPositionalParams& Position)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetLightCardPosition is not implemented yet"));
}

FDisplayClusterPositionalParams UDisplayClusterLightCardEditorSubsystem::WorldLocationToLightCardPosition(ADisplayClusterRootActor* RootActor, const FVector& WorldLocation)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("WorldLocationToLightCardPosition is not implemented yet"));
	return {};
}

FTransform UDisplayClusterLightCardEditorSubsystem::LightCardPositionToWorldTransform(ADisplayClusterRootActor* RootActor, const FDisplayClusterPositionalParams& Position)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("LightCardPositionToWorldTransform is not implemented yet"));
	return {};
}

FDisplayClusterPositionalParams UDisplayClusterLightCardEditorSubsystem::ViewPointToLightCardPosition(ADisplayClusterRootActor* RootActor, EDisplayClusterLightCardEditorProjection Projection, const FVector2D& ViewPoint)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("ViewPointToLightCardPosition is not implemented yet"));
	return {};
}

FDisplayClusterLightCardLabelSettings UDisplayClusterLightCardEditorSubsystem::GetLightCardLabelSettings()
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetLightCardLabelSettings is not implemented yet"));
	return {};
}

void UDisplayClusterLightCardEditorSubsystem::SetLightCardLabelSettings(ADisplayClusterRootActor* RootActor, const FDisplayClusterLightCardLabelSettings& Settings)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetLightCardLabelSettings is not implemented yet"));
}
