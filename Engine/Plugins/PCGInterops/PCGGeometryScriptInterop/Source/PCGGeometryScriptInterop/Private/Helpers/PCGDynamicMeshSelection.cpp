// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGDynamicMeshSelection.h"

#include "Utils/PCGLogErrors.h"

#include "UDynamicMesh.h"
#include "GeometryScript/MeshSelectionFunctions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynamicMeshSelection)

#define LOCTEXT_NAMESPACE "PCGDynamicMeshSelection"

bool FPCGDynamicMeshSelection::Select(UDynamicMesh* Mesh, FGeometryScriptMeshSelection& OutSelection) const
{
	check(Mesh);

	OutSelection = FGeometryScriptMeshSelection();

	switch (Mode)
	{
	case EPCGDynamicMeshSelectionMode::All:
		UGeometryScriptLibrary_MeshSelectionFunctions::CreateSelectAllMeshSelection(Mesh, OutSelection);
		return !OutSelection.IsEmpty();

	case EPCGDynamicMeshSelectionMode::SharpEdges:
		UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshSharpEdges(Mesh, OutSelection, SharpEdgeAngle);
		return !OutSelection.IsEmpty();

	case EPCGDynamicMeshSelectionMode::PolyGroupIDs:
		for (const int32 PolyGroupID : PolyGroupIDs)
		{
			FGeometryScriptMeshSelection GroupSelection;
			UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshElementsByPolygroup(Mesh, FGeometryScriptGroupLayer(), PolyGroupID, GroupSelection);
			OutSelection.CombineSelectionInPlace(GroupSelection, EGeometryScriptCombineSelectionMode::Add);
		}
		break;

	case EPCGDynamicMeshSelectionMode::MaterialIDs:
		for (const int32 MaterialID : MaterialIDs)
		{
			FGeometryScriptMeshSelection MaterialSelection;
			UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshElementsByMaterialID(Mesh, MaterialID, MaterialSelection);
			OutSelection.CombineSelectionInPlace(MaterialSelection, EGeometryScriptCombineSelectionMode::Add);
		}
		break;

	case EPCGDynamicMeshSelectionMode::NormalDirection:
		UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshElementsByNormalAngle(Mesh, OutSelection, Normal, MaxAngle);
		break;

	case EPCGDynamicMeshSelectionMode::Box:
		UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshElementsInBox(Mesh, OutSelection, Box);
		break;

	default:
		// Mode can be overridden by an attribute, so an invalid value is a user error and not a programming one.
		PCGLog::LogErrorOnGraph(LOCTEXT("InvalidSelectionMode", "Invalid dynamic mesh selection mode"));
		return false;
	}

	if (bInvert)
	{
		FGeometryScriptMeshSelection InvertedSelection;
		UGeometryScriptLibrary_MeshSelectionFunctions::InvertMeshSelection(Mesh, OutSelection, InvertedSelection);
		OutSelection = MoveTemp(InvertedSelection);
	}

	return !OutSelection.IsEmpty();
}

#undef LOCTEXT_NAMESPACE
