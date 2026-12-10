// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGBevelMesh.h"

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Helpers/PCGGeometryHelpers.h"

#include "UDynamicMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGBevelMesh)

#define LOCTEXT_NAMESPACE "PCGBevelMeshElement"

#if WITH_EDITOR
FName UPCGBevelMeshSettings::GetDefaultNodeName() const
{
	return FName(TEXT("BevelMesh"));
}

FText UPCGBevelMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Bevel Mesh");
}

FText UPCGBevelMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Bevel the selected edges of dynamic meshes. Meshes where nothing is selected are left unchanged.");
}

EPCGChangeType UPCGBevelMeshSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGBevelMeshSettings, BevelMode))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

FString UPCGBevelMeshSettings::GetAdditionalTitleInformation() const
{
#if WITH_EDITOR
	if (IsPropertyOverriddenByPin(GET_MEMBER_NAME_CHECKED(UPCGBevelMeshSettings, BevelMode)))
	{
		return FString();
	}
#endif // WITH_EDITOR

	return StaticEnum<EGeometryScriptMeshBevelSelectionMode>()->GetDisplayNameTextByValue(static_cast<int64>(BevelMode)).ToString();
}

FPCGElementPtr UPCGBevelMeshSettings::CreateElement() const
{
	return MakeShared<FPCGBevelMeshElement>();
}

bool FPCGBevelMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGBevelMeshElement::Execute);

	check(InContext);

	const UPCGBevelMeshSettings* Settings = InContext->GetInputSettings<UPCGBevelMeshSettings>();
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
			UGeometryScriptLibrary_MeshModelingFunctions::ApplyMeshBevelSelection(Mesh, MeshSelection, Settings->BevelMode, Settings->BevelOptions, Debug);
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
