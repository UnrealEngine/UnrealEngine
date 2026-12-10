// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGExtrudeMesh.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGExtrudeMesh)

#define LOCTEXT_NAMESPACE "PCGExtrudeMeshElement"

#if WITH_EDITOR
FName UPCGExtrudeMeshSettings::GetDefaultNodeName() const
{
	return FName(TEXT("ExtrudeMesh"));
}

FText UPCGExtrudeMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Extrude Mesh");
}

FText UPCGExtrudeMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Extrude the selected faces of dynamic meshes.");
}

EPCGChangeType UPCGExtrudeMeshSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGExtrudeMeshSettings, Mode))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

FString UPCGExtrudeMeshSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGExtrudeMeshSettings, Mode)))
	{
		return FString();
	}
#endif // WITH_EDITOR

	return StaticEnum<EPCGExtrudeMeshMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode)).ToString();
}

FPCGElementPtr UPCGExtrudeMeshSettings::CreateElement() const
{
	return MakeShared<FPCGExtrudeMeshElement>();
}

bool FPCGExtrudeMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGExtrudeMeshElement::Execute);

	check(InContext);

	const UPCGExtrudeMeshSettings* Settings = InContext->GetInputSettings<UPCGExtrudeMeshSettings>();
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
		FGeometryScriptMeshSelection MeshSelection;
		if (Settings->Selection.Select(Mesh, MeshSelection))
		{
			if (Settings->Mode == EPCGExtrudeMeshMode::Linear)
			{
				UGeometryScriptLibrary_MeshModelingFunctions::ApplyMeshLinearExtrudeFaces(Mesh, Settings->LinearOptions, MeshSelection, Debug);
			}
			else
			{
				UGeometryScriptLibrary_MeshModelingFunctions::ApplyMeshOffsetFaces(Mesh, Settings->OffsetOptions, MeshSelection, Debug);
			}

#if !NO_LOGGING
			PCGGeometryHelpers::GeometryScriptDebugToPCGLog(InContext, Debug);
			Debug->Messages.Reset();
#endif // !NO_LOGGING
		}

		InContext->OutputData.TaggedData.Emplace_GetRef(Input).Data = OutputData;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
