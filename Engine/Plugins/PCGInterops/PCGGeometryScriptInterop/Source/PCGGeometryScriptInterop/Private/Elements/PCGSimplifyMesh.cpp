// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSimplifyMesh.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSimplifyMesh)

#define LOCTEXT_NAMESPACE "PCGSimplifyMeshElement"

#if WITH_EDITOR
FName UPCGSimplifyMeshSettings::GetDefaultNodeName() const
{
	return FName(TEXT("SimplifyMesh"));
}

FText UPCGSimplifyMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Simplify Mesh");
}

FText UPCGSimplifyMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Reduce the number of triangles of dynamic meshes.");
}

EPCGChangeType UPCGSimplifyMeshSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGSimplifyMeshSettings, Mode))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

FString UPCGSimplifyMeshSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGSimplifyMeshSettings, Mode)))
	{
		return FString();
	}
#endif // WITH_EDITOR

	return StaticEnum<EPCGSimplifyMeshMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode)).ToString();
}

FPCGElementPtr UPCGSimplifyMeshSettings::CreateElement() const
{
	return MakeShared<FPCGSimplifyMeshElement>();
}

bool FPCGSimplifyMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSimplifyMeshElement::Execute);

	check(InContext);

	const UPCGSimplifyMeshSettings* Settings = InContext->GetInputSettings<UPCGSimplifyMeshSettings>();
	check(Settings);

#if !NO_LOGGING
	UGeometryScriptDebug* Debug = FPCGContext::NewObject_AnyThread<UGeometryScriptDebug>(InContext);
#else
	UGeometryScriptDebug* Debug = nullptr;
#endif // !NO_LOGGING

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		UPCGDynamicMeshData* OutputData = CopyOrSteal(Input, InContext);
		if (!OutputData)
		{
			continue;
		}

		UDynamicMesh* Mesh = OutputData->GetMutableDynamicMesh();

		switch (Settings->Mode)
		{
		case EPCGSimplifyMeshMode::TriangleCount:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToTriangleCount(Mesh, Settings->TriangleCount, Settings->SimplifyOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::TrianglePercentage:
		{
			const int32 TargetTriangleCount = FMath::Max(1, FMath::RoundToInt32(Mesh->GetTriangleCount() * Settings->TrianglePercentage / 100.0));
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToTriangleCount(Mesh, TargetTriangleCount, Settings->SimplifyOptions, Debug);
			break;
		}

		case EPCGSimplifyMeshMode::VertexCount:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToVertexCount(Mesh, Settings->VertexCount, Settings->SimplifyOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::Tolerance:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToTolerance(Mesh, Settings->Tolerance, Settings->SimplifyOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::EdgeLength:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToEdgeLength(Mesh, Settings->EdgeLength, Settings->SimplifyOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::ClusterEdgeLength:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplyClusterSimplifyToEdgeLength(Mesh, Settings->EdgeLength, Settings->ClusterOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::Planar:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToPlanar(Mesh, Settings->PlanarOptions, Debug);
			break;

		case EPCGSimplifyMeshMode::PolyGroupTopology:
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToPolygroupTopology(Mesh, Settings->PolyGroupOptions, Settings->GroupLayer, Debug);
			break;

		default:
			checkNoEntry();
			break;
		}

#if !NO_LOGGING
		PCGGeometryHelpers::GeometryScriptDebugToPCGLog(InContext, Debug);
		Debug->Messages.Reset();
#endif // !NO_LOGGING

		InContext->OutputData.TaggedData.Emplace_GetRef(Input).Data = OutputData;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
