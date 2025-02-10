// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/AvaShapesEditorShapeAreaToolBase.h"
#include "AvaShapesEditorShapeToolRectangle.generated.h"

UCLASS()
class UAvaShapesEditorShapeToolRectangle : public UAvaShapesEditorShapeAreaToolBase
{
	GENERATED_BODY()

public:
	static const TCHAR* SquareToolIdentifier;
	static const TCHAR* RectangleToolIdentifier;
	
	UAvaShapesEditorShapeToolRectangle();

	//~ Begin UAvaInteractiveToolsToolBase
	virtual void OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule) override;
	//~ End UAvaInteractiveToolsToolBase

protected:
	//~ Begin UAvaShapesEditorShapeToolBase
	virtual void InitShape(UAvaShapeDynamicMeshBase* InShape) const override;
	//~ End UAvaShapesEditorShapeToolBase
};
