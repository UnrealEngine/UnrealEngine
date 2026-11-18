// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsFieldSceneExtension.h"

#include "PhysicsField/PhysicsFieldComponent.h"
#include "RenderingThread.h"
#include "SceneRendering.h"
#include "ShaderPrint.h"

IMPLEMENT_SCENE_EXTENSION(FPhysicsFieldSceneExtension);

void FPhysicsFieldSceneExtension::SetPhysicsField(FPhysicsFieldSceneProxy* PhysicsFieldSceneProxy)
{
	check(PhysicsFieldSceneProxy);

	ENQUEUE_RENDER_COMMAND(FSetPhysicsFieldCommand)(
		[this, PhysicsFieldSceneProxy] (FRHICommandListBase&)
		{
			PhysicsField = PhysicsFieldSceneProxy;
		});
}

void FPhysicsFieldSceneExtension::ShowPhysicsField()
{
	// Set the shader print/debug values if
	// physics field visualisation has been enabled
	if (PhysicsField && PhysicsField->FieldResource && PhysicsField->FieldResource->FieldInfos.bShowFields)
	{
		// Force ShaderPrint on.
		ShaderPrint::SetEnabled(true);
		ShaderPrint::RequestSpaceForLines(128000);
	}
}

void FPhysicsFieldSceneExtension::ResetPhysicsField()
{
	ENQUEUE_RENDER_COMMAND(FResetPhysicsFieldCommand)(
		[this] (FRHICommandListBase&)
		{
			PhysicsField = nullptr;
		});
}

void FPhysicsFieldSceneExtension::UpdatePhysicsField(FRDGBuilder& GraphBuilder, FViewInfo& View)
{
	if (PhysicsField && PhysicsField->FieldResource)
	{
		PhysicsField->FieldResource->FieldInfos.ViewOrigin = View.ViewMatrices.GetViewOrigin();
		if (View.Family )
		{
			PhysicsField->FieldResource->FieldInfos.bShowFields = View.Family->EngineShowFlags.PhysicsField;
			ShowPhysicsField();
		}
	}
}
