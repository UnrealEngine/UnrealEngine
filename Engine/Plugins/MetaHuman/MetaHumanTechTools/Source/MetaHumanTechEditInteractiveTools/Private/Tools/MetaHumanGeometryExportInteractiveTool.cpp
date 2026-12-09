// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanGeometryExportInteractiveTool.h"

#include "ContextObjectStore.h"
#include "Engine/SkeletalMesh.h"
#include "IAssetTools.h"
#include "InteractiveToolManager.h"
#include "MetaHumanGeometryExportTool.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanTechEditInteractiveToolsLog.h"
#include "Misc/ScopedSlowTask.h"
#include "ToolContextInterfaces.h"
#include "Tools/CharacterEditToolRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanGeometryExportInteractiveTool)

#define LOCTEXT_NAMESPACE "MetaHumanGeometryExportInteractiveTool"

TArray<FString> UMetaHumanGeometryExportInteractiveToolProperties::GetAppearanceOptions() const
{
	return AppearanceOptions;
}

bool UMetaHumanGeometryExportInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	if (!IsValid(SceneState.ToolManager))
	{
		return false;
	}
	const UContextObjectStore* ContextObjectStore = SceneState.ToolManager->GetContextObjectStore();
	if (!IsValid(ContextObjectStore))
	{
		return false;
	}
	if (const UCharacterEditToolRegistry* Registry = ContextObjectStore->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Find<UMetaHumanGeometryExportTool>(ToolName) != nullptr
			&& Registry->Find<UMetaHumanSkeletalMeshEditTool>(SkeletalMeshToolName) != nullptr;
	}
	return false;
}

UInteractiveTool* UMetaHumanGeometryExportInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMetaHumanGeometryExportInteractiveTool* Tool = NewObject<UMetaHumanGeometryExportInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->SkeletalMeshToolName = SkeletalMeshToolName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

void UMetaHumanGeometryExportInteractiveTool::Setup()
{
	Super::Setup();
	SetToolDisplayName(DisplayName);
	if (const UCharacterEditToolRegistry* Registry = GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		UMetaHumanGeometryExportTool* Tool = Registry->Find<UMetaHumanGeometryExportTool>(ToolName);
		const UMetaHumanSkeletalMeshEditTool* SkeletalMeshTool = Registry->Find<UMetaHumanSkeletalMeshEditTool>(SkeletalMeshToolName);
		if (ensure(Tool && SkeletalMeshTool))
		{
			Tool->SetSkelMeshState(SkeletalMeshTool->GetCommittedState());
			ExportTool = Tool;
		}
	}
	Properties = NewObject<UMetaHumanGeometryExportInteractiveToolProperties>(this);
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this);
	if (UMetaHumanGeometryExportTool* Tool = ExportTool.Get())
	{
		Properties->AppearanceOptions = Tool->GetAppearanceNames();
		if (Properties->AppearanceOptions.IsEmpty())
		{
			Properties->Appearance.Reset();
		}
		else if (!Properties->AppearanceOptions.Contains(Properties->Appearance))
		{
			Properties->Appearance = Tool->GetDefaultAppearance().ToString();
		}
		Properties->BaseName = Tool->GetExportBaseName();
	}
	InvalidateExportValidation();
}

void UMetaHumanGeometryExportInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (Properties)
	{
		Properties->SaveProperties(this);
	}
	Properties = nullptr;
	ExportTool.Reset();
	Super::Shutdown(ShutdownType);
}

bool UMetaHumanGeometryExportInteractiveTool::CanExport(FText& OutReason) const
{
	if (bExportValidationDirty)
	{
		bCachedCanExport = ValidateExport(CachedExportReason);
		bExportValidationDirty = false;
	}
	OutReason = CachedExportReason;
	return bCachedCanExport;
}

void UMetaHumanGeometryExportInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);
	if (PropertySet == Properties)
	{
		InvalidateExportValidation();
	}
}

void UMetaHumanGeometryExportInteractiveTool::InvalidateExportValidation()
{
	bExportValidationDirty = true;
}

bool UMetaHumanGeometryExportInteractiveTool::ValidateExport(FText& OutReason) const
{
	if (!ExportTool.IsValid() || !Properties)
	{
		OutReason = LOCTEXT("MissingContext", "The character export context is unavailable.");
		return false;
	}
	const FMetaHumanGeometryExportParams Params
	{
		.ProjectPath = Properties->ProjectPath.Path,
		.BaseName = Properties->BaseName,
		.bHead = Properties->bHead,
		.bBody = Properties->bBody,
	};
	if (!UMetaHumanGeometryExportTool::ValidateDestination(Params, OutReason))
	{
		return false;
	}
	if (!Properties->AppearanceOptions.IsEmpty() && !Properties->AppearanceOptions.Contains(Properties->Appearance))
	{
		OutReason = LOCTEXT("InvalidAppearance", "Choose an available appearance.");
		return false;
	}
	OutReason = FText::GetEmpty();
	return true;
}

void UMetaHumanGeometryExportInteractiveTool::Export()
{
	FText Reason;
	if (!ValidateExport(Reason))
	{
		GetToolManager()->DisplayMessage(Reason, EToolMessageLevel::UserError);
		return;
	}
	const FMetaHumanGeometryExportParams Params
	{
		.ProjectPath = Properties->ProjectPath.Path,
		.BaseName = Properties->BaseName,
		.Appearance = FName(*Properties->Appearance),
		.bHead = Properties->bHead,
		.bBody = Properties->bBody,
	};
	FScopedSlowTask SlowTask(1.0f, LOCTEXT("Exporting", "Exporting skeletal meshes..."));
	SlowTask.MakeDialog();
	SlowTask.EnterProgressFrame();
	const FMetaHumanGeometryExportResult Result = ExportTool->Export(Params);
	if (!Result.Assets.IsEmpty())
	{
		TArray<UObject*> ToSync;
		for (USkeletalMesh* Asset : Result.Assets)
		{
			ToSync.Add(Asset);
		}
		IAssetTools::Get().SyncBrowserToAssets(ToSync);
	}
	if (Result.bHeadFailed)
	{
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Error, "Failed to export the head skeletal mesh");
	}
	if (Result.bBodyFailed)
	{
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Error, "Failed to export the body skeletal mesh");
	}
	if (Result.bMaterialsFailed)
	{
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Warning, "Exported mesh materials could not be fully applied");
	}
	if (Result.bHeadFailed || Result.bBodyFailed)
	{
		GetToolManager()->DisplayMessage(
			Result.Assets.IsEmpty()
				? LOCTEXT("ExportFailed", "No skeletal meshes were exported. See the Output Log for details.")
				: Result.bMaterialsFailed
					? LOCTEXT("ExportPartiallyFailedWithMaterials", "Some skeletal meshes were exported, but other meshes failed and materials could not be fully applied. See the Output Log for details.")
					: LOCTEXT("ExportPartiallyFailed", "Some skeletal meshes were exported, but other meshes failed. See the Output Log for details."),
			EToolMessageLevel::UserError);
	}
	else if (Result.bMaterialsFailed)
	{
		GetToolManager()->DisplayMessage(
			LOCTEXT("ExportMaterialsIncomplete", "Skeletal meshes were exported, but materials could not be fully applied. See the Output Log for details."),
			EToolMessageLevel::UserWarning);
	}
	else
	{
		GetToolManager()->DisplayMessage(LOCTEXT("ExportSucceeded", "Geometry export completed."), EToolMessageLevel::UserNotification);
	}
}

#undef LOCTEXT_NAMESPACE
