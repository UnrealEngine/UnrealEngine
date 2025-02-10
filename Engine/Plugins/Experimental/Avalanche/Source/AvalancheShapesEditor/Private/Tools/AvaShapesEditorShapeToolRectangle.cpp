// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/AvaShapesEditorShapeToolRectangle.h"
#include "AvaShapesEditorCommands.h"
#include "Builders/AvaInteractiveToolsToolBuilder.h"
#include "DynamicMeshes/AvaShapeRectangleDynMesh.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "AvaShapesEditorShapeToolRectangle"

const TCHAR* UAvaShapesEditorShapeToolRectangle::SquareToolIdentifier = TEXT("Parametric Square Tool");
const TCHAR* UAvaShapesEditorShapeToolRectangle::RectangleToolIdentifier = TEXT("Parametric Rectangle Tool");

UAvaShapesEditorShapeToolRectangle::UAvaShapesEditorShapeToolRectangle()
{
	ShapeClass = UAvaShapeRectangleDynamicMesh::StaticClass();
}

void UAvaShapesEditorShapeToolRectangle::OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule)
{
	Super::OnRegisterTool(InAITModule);

	FAvaInteractiveToolsToolParameters SquareToolParameters = 
	{
		FAvaShapesEditorCommands::Get().Tool_Shape_Square,
		SquareToolIdentifier,
		1000,
		FAvalancheInteractiveToolsCreateBuilder::CreateLambda(
			[](UEdMode* InEdMode)
			{
				return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaShapesEditorShapeToolRectangle>(InEdMode);
			}),
		nullptr,
		CreateFactory<UAvaShapeRectangleDynamicMesh>()
	};

	InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryName2D, MoveTemp(SquareToolParameters));

	FAvaInteractiveToolsToolParameters RectangleToolParameters = 
	{
		FAvaShapesEditorCommands::Get().Tool_Shape_Rectangle,
		RectangleToolIdentifier,
		1001,
		FAvalancheInteractiveToolsCreateBuilder::CreateLambda(
			[](UEdMode* InEdMode)
			{
				return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaShapesEditorShapeToolRectangle>(InEdMode);
			}),
		nullptr,
		CreateFactory<UAvaShapeRectangleDynamicMesh>()
	};

	InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryName2D, MoveTemp(RectangleToolParameters));
}

void UAvaShapesEditorShapeToolRectangle::InitShape(UAvaShapeDynamicMeshBase* InShape) const
{
	UAvaShapeRectangleDynamicMesh* Rectangle = Cast<UAvaShapeRectangleDynamicMesh>(InShape);
	check(Rectangle);

	if (GetActiveToolIdentifier().Equals(SquareToolIdentifier))
	{
		Rectangle->SetSize2D({DefaultDim, DefaultDim});
	}
	else
	{
		Rectangle->SetSize2D({160, 90});
	}

	Super::InitShape(InShape);
}

#undef LOCTEXT_NAMESPACE
