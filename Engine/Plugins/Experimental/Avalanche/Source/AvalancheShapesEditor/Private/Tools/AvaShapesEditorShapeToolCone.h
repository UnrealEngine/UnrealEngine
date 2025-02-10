// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/AvaShapesEditorShapeAreaToolBase.h"
#include "AvaShapesEditorShapeToolCone.generated.h"

UCLASS()
class UAvaShapesEditorShapeToolCone : public UAvaShapesEditorShapeAreaToolBase
{
	GENERATED_BODY()

public:
	static const TCHAR* ConeToolIdentifier;
	static const TCHAR* CylinderToolIdentifier;

	UAvaShapesEditorShapeToolCone();

	//~ Begin UAvaInteractiveToolsToolBase
	virtual void OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule) override;
	//~ End UAvaInteractiveToolsToolBase

protected:
	//~ Begin UAvaShapesEditorShapeToolBase
	virtual void InitShape(UAvaShapeDynamicMeshBase* InShape) const override;
	//~ End UAvaShapesEditorShapeToolBase
};
