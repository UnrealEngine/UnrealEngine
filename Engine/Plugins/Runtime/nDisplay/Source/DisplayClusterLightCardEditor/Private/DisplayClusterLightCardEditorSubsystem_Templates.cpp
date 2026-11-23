// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterLightCardEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

UDisplayClusterLightCardTemplate* UDisplayClusterLightCardEditorSubsystem::CreateLightCardTemplate(ADisplayClusterLightCardActor* LightCard, const FString& AssetPath)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("CreateLightCardTemplate is not implemented yet"));
	return {};
}

TArray<UDisplayClusterLightCardTemplate*> UDisplayClusterLightCardEditorSubsystem::GetLightCardTemplates(bool bFavoritesOnly)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetLightCardTemplates is not implemented yet"));
	return {};
}

bool UDisplayClusterLightCardEditorSubsystem::IsLightCardTemplateFavorite(UDisplayClusterLightCardTemplate* Template)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("IsLightCardTemplateFavorite is not implemented yet"));
	return {};
}

void UDisplayClusterLightCardEditorSubsystem::SetLightCardTemplateFavorite(UDisplayClusterLightCardTemplate* Template, bool bFavorite)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetLightCardTemplateFavorite is not implemented yet"));
}
