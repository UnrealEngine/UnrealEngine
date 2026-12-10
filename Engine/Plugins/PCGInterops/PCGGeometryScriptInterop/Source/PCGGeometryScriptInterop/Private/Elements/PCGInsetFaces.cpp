// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGInsetFaces.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGInsetFaces)

#define LOCTEXT_NAMESPACE "PCGInsetFacesElement"

#if WITH_EDITOR
FName UPCGInsetFacesSettings::GetDefaultNodeName() const
{
	return FName(TEXT("InsetFaces"));
}

FText UPCGInsetFacesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Inset Faces");
}

FText UPCGInsetFacesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Inset or outset the selected faces of dynamic meshes.");
}
#endif // WITH_EDITOR

FPCGElementPtr UPCGInsetFacesSettings::CreateElement() const
{
	return MakeShared<FPCGInsetFacesElement>();
}

bool FPCGInsetFacesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGInsetFacesElement::Execute);

	check(InContext);

	const UPCGInsetFacesSettings* Settings = InContext->GetInputSettings<UPCGInsetFacesSettings>();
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
			UGeometryScriptLibrary_MeshModelingFunctions::ApplyMeshInsetOutsetFaces(Mesh, Settings->InsetOptions, MeshSelection, Debug);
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
