// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGSubdivideMesh.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSubdivideMesh)

#define LOCTEXT_NAMESPACE "PCGSubdivideMeshElement"

#if WITH_EDITOR
FName UPCGSubdivideMeshSettings::GetDefaultNodeName() const
{
	return FName(TEXT("SubdivideMesh"));
}

FText UPCGSubdivideMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Subdivide Mesh");
}

FText UPCGSubdivideMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Subdivide every triangle of dynamic meshes.");
}

EPCGChangeType UPCGSubdivideMeshSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGSubdivideMeshSettings, Mode))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

FString UPCGSubdivideMeshSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGSubdivideMeshSettings, Mode)))
	{
		return FString();
	}
#endif // WITH_EDITOR

	return StaticEnum<EPCGSubdivideMeshMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode)).ToString();
}

FPCGElementPtr UPCGSubdivideMeshSettings::CreateElement() const
{
	return MakeShared<FPCGSubdivideMeshElement>();
}

bool FPCGSubdivideMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSubdivideMeshElement::Execute);

	check(InContext);

	const UPCGSubdivideMeshSettings* Settings = InContext->GetInputSettings<UPCGSubdivideMeshSettings>();
	check(Settings);

#if !NO_LOGGING
	UGeometryScriptDebug* Debug = FPCGContext::NewObject_AnyThread<UGeometryScriptDebug>(InContext);
#else
	UGeometryScriptDebug* Debug = nullptr;
#endif // !NO_LOGGING

	const int32 TessellationLevel = FMath::Clamp(Settings->TessellationLevel, 0, 8);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		UPCGDynamicMeshData* OutputData = CopyOrSteal(Input, InContext);
		if (!OutputData)
		{
			continue;
		}

		UDynamicMesh* Mesh = OutputData->GetMutableDynamicMesh();
		if (Settings->Mode == EPCGSubdivideMeshMode::Uniform)
		{
			UGeometryScriptLibrary_MeshSubdivideFunctions::ApplyUniformTessellation(Mesh, TessellationLevel, Debug);
		}
		else
		{
			UGeometryScriptLibrary_MeshSubdivideFunctions::ApplyPNTessellation(Mesh, Settings->SmoothOptions, TessellationLevel, Debug);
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
