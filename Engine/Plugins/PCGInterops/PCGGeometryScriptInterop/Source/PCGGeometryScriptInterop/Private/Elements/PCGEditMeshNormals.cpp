// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGEditMeshNormals.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"
#include "Utils/PCGLogErrors.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGEditMeshNormals)

#define LOCTEXT_NAMESPACE "PCGEditMeshNormalsElement"

#if WITH_EDITOR
FName UPCGEditMeshNormalsSettings::GetDefaultNodeName() const
{
	return FName(TEXT("EditMeshNormals"));
}

FText UPCGEditMeshNormalsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Edit Mesh Normals");
}

FText UPCGEditMeshNormalsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Edit the normals of dynamic meshes.");
}

EPCGChangeType UPCGEditMeshNormalsSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGEditMeshNormalsSettings, Operation))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

FString UPCGEditMeshNormalsSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGEditMeshNormalsSettings, Operation)))
	{
		return FString();
	}
#endif // WITH_EDITOR

	return StaticEnum<EPCGEditMeshNormalsOperation>()->GetDisplayNameTextByValue(static_cast<int64>(Operation)).ToString();
}

FPCGElementPtr UPCGEditMeshNormalsSettings::CreateElement() const
{
	return MakeShared<FPCGEditMeshNormalsElement>();
}

bool FPCGEditMeshNormalsElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGEditMeshNormalsElement::Execute);

	check(InContext);

	const UPCGEditMeshNormalsSettings* Settings = InContext->GetInputSettings<UPCGEditMeshNormalsSettings>();
	check(Settings);

#if !NO_LOGGING
	UGeometryScriptDebug* Debug = FPCGContext::NewObject_AnyThread<UGeometryScriptDebug>(InContext);
#else
	UGeometryScriptDebug* Debug = nullptr;
#endif // !NO_LOGGING
	const bool bSelectAll = Settings->Selection.Mode == EPCGDynamicMeshSelectionMode::All;

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		UPCGDynamicMeshData* OutputData = CopyOrSteal(Input, InContext);
		if (!OutputData)
		{
			continue;
		}

		InContext->OutputData.TaggedData.Emplace_GetRef(Input).Data = OutputData;

		UDynamicMesh* Mesh = OutputData->GetMutableDynamicMesh();
		FGeometryScriptMeshSelection MeshSelection;

		switch (Settings->Operation)
		{
		case EPCGEditMeshNormalsOperation::Recompute:
			if (bSelectAll)
			{
				UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormals(Mesh, Settings->CalculateOptions, /*bDeferChangeNotifications=*/false, Debug);
			}
			else if (Settings->Selection.Select(Mesh, MeshSelection))
			{
				UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormalsForMeshSelection(Mesh, MeshSelection, Settings->CalculateOptions, /*bDeferChangeNotifications=*/false, Debug);
			}
			else
			{
				continue;
			}
			break;

		case EPCGEditMeshNormalsOperation::SplitByAngle:
			UGeometryScriptLibrary_MeshNormalsFunctions::ComputeSplitNormals(Mesh, Settings->SplitOptions, Settings->CalculateOptions, Debug);
			break;

		case EPCGEditMeshNormalsOperation::Smooth:
			UGeometryScriptLibrary_MeshNormalsFunctions::SetPerVertexNormals(Mesh, Debug);
			// SetPerVertexNormals always uses the default weighting, so recompute to apply CalculateOptions.
			UGeometryScriptLibrary_MeshNormalsFunctions::RecomputeNormals(Mesh, Settings->CalculateOptions, /*bDeferChangeNotifications=*/false, Debug);
			break;

		case EPCGEditMeshNormalsOperation::Facet:
			UGeometryScriptLibrary_MeshNormalsFunctions::SetPerFaceNormals(Mesh, Debug);
			break;

		case EPCGEditMeshNormalsOperation::HardenSelectedEdges:
		case EPCGEditMeshNormalsOperation::SoftenSelectedEdges:
			if (!Settings->Selection.Select(Mesh, MeshSelection))
			{
				continue;
			}

			UGeometryScriptLibrary_MeshNormalsFunctions::SetSplitNormalsAlongSelectedEdges(Mesh, MeshSelection,
				/*bSplit=*/Settings->Operation == EPCGEditMeshNormalsOperation::HardenSelectedEdges, /*bRecalculateNormals=*/true, Settings->CalculateOptions, /*bDeferChangeNotifications=*/false, Debug);
			break;

		case EPCGEditMeshNormalsOperation::Flip:
			if (bSelectAll)
			{
				UGeometryScriptLibrary_MeshNormalsFunctions::FlipNormals(Mesh, Debug);
			}
			else if (Settings->Selection.Select(Mesh, MeshSelection))
			{
				UGeometryScriptLibrary_MeshNormalsFunctions::FlipTriangleSelectionNormals(Mesh, MeshSelection, /*bFlipTriangleOrientation=*/true, /*bFlipNormalDirection=*/true, Debug);
			}
			else
			{
				continue;
			}
			break;

		default:
			// Operation can be overridden by an attribute, so an invalid value is a user error and not a programming one.
			PCGLog::LogErrorOnGraph(LOCTEXT("InvalidOperation", "Invalid normals operation"), InContext);
			continue;
		}

		if (Settings->bComputeTangents)
		{
			UGeometryScriptLibrary_MeshNormalsFunctions::ComputeTangents(Mesh, Settings->TangentsOptions, Debug);
		}

#if !NO_LOGGING
		PCGGeometryHelpers::GeometryScriptDebugToPCGLog(InContext, Debug);
		Debug->Messages.Reset();
#endif // !NO_LOGGING
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
