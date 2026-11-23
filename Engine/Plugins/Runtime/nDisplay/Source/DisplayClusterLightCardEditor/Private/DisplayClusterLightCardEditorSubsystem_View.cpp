// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterLightCardEditorSubsystem.h"
#include "DisplayClusterScriptErrors.h"

// Not implemented yet: each function raises a script error.

EDisplayClusterLightCardEditorProjection UDisplayClusterLightCardEditorSubsystem::GetLightCardEditorProjection()
{
	UE::DisplayCluster::Script::RaiseError(TEXT("GetLightCardEditorProjection is not implemented yet"));
	return {};
}

void UDisplayClusterLightCardEditorSubsystem::SetLightCardEditorProjection(EDisplayClusterLightCardEditorProjection Projection)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("SetLightCardEditorProjection is not implemented yet"));
}

void UDisplayClusterLightCardEditorSubsystem::RenderStageProjection(ADisplayClusterRootActor* RootActor, EDisplayClusterLightCardEditorProjection Projection, UTextureRenderTarget2D* RenderTarget)
{
	UE::DisplayCluster::Script::RaiseError(TEXT("RenderStageProjection is not implemented yet"));
}
