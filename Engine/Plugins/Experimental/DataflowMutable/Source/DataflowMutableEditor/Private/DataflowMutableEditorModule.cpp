// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowMutableEditorModule.h"

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowCore.h"
#include "Nodes/COInstanceGeneratorNode.h"

IMPLEMENT_MODULE(FDataflowMutableEditorModule, DataflowMutableEditor);

void FDataflowMutableEditorModule::StartupModule()
{
	// Mian nodeS
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCOInstanceGeneratorNode);

	// Support nodes
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCOInstanceGetComponentMesh);

	// Parameter nodes
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCOInstanceMeshParameterNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCOInstanceTextureParameterNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCOInstanceMaterialParameterNode);
}
