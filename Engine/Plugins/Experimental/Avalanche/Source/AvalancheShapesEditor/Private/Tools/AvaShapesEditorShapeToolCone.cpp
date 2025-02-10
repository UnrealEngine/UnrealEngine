// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/AvaShapesEditorShapeToolCone.h"
#include "AvaShapesEditorCommands.h"
#include "Builders/AvaInteractiveToolsToolBuilder.h"
#include "DynamicMeshes/AvaShapeConeDynMesh.h"
#include "UObject/ConstructorHelpers.h"

const TCHAR* UAvaShapesEditorShapeToolCone::ConeToolIdentifier = TEXT("Parametric Cone Tool");
const TCHAR* UAvaShapesEditorShapeToolCone::CylinderToolIdentifier = TEXT("Parametric Cylinder Tool");

UAvaShapesEditorShapeToolCone::UAvaShapesEditorShapeToolCone()
{
	ShapeClass = UAvaShapeConeDynamicMesh::StaticClass();
}

void UAvaShapesEditorShapeToolCone::OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule)
{
	Super::OnRegisterTool(InAITModule);

	FAvaInteractiveToolsToolParameters ConeToolParameters = 
	{
		FAvaShapesEditorCommands::Get().Tool_Shape_Cone,
		ConeToolIdentifier,
		3000,
		FAvalancheInteractiveToolsCreateBuilder::CreateLambda(
			[](UEdMode* InEdMode)
			{
				return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaShapesEditorShapeToolCone>(InEdMode);
			}),
		nullptr,
		CreateFactory<UAvaShapeConeDynamicMesh>()
	};

	InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryName3D, MoveTemp(ConeToolParameters));
	
	FAvaInteractiveToolsToolParameters CylinderToolParameters = 
	{
		FAvaShapesEditorCommands::Get().Tool_Shape_Cylinder,
		CylinderToolIdentifier,
		3000,
		FAvalancheInteractiveToolsCreateBuilder::CreateLambda(
			[](UEdMode* InEdMode)
			{
				return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaShapesEditorShapeToolCone>(InEdMode);
			}),
		nullptr,
		CreateFactory<UAvaShapeConeDynamicMesh>()
	};

	InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryName3D, MoveTemp(CylinderToolParameters));
}

void UAvaShapesEditorShapeToolCone::InitShape(UAvaShapeDynamicMeshBase* InShape) const
{
	UAvaShapeConeDynamicMesh* Cone = Cast<UAvaShapeConeDynamicMesh>(InShape);

	check(Cone);

	Cone->SetSize3D({DefaultDim, DefaultDim, DefaultDim});

	if (GetActiveToolIdentifier().Equals(CylinderToolIdentifier))
	{
		Cone->SetTopRadius(1.f);
	}

	Super::InitShape(InShape);
}
