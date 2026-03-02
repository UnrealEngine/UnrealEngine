// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DSceneViewExtension.h"
#include "IText3DBuildSystem.h"
#include "SceneView.h"
#include "Utilities/Text3DUtilities.h"

namespace UE::Text3D
{

void FText3DSceneViewExtension::SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)
{
	if (!InViewFamily.Scene)
	{
		return;
	}
	if (const IText3DBuildSystemInterface* const BuildSystem = Utilities::FindBuildSystem(InViewFamily.Scene->GetWorld()))
	{
		BuildSystem->HidePrimitivesBeingBuilt(InView);
	}
}

bool FText3DSceneViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& InContext) const
{
	const IText3DBuildSystemInterface* const BuildSystem = Utilities::FindBuildSystem(InContext.GetWorld());
	return BuildSystem && BuildSystem->IsPendingBuildCompletion();
}

} // UE::Text3D
