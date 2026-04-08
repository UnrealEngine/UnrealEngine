// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorExportTools.h"

#include "DCC/MetaHumanCharacterDCCExport.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "MetaHumanCharacter.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorExportTools"

// DCC Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorDCCExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorDCCExportProperties>(this);
}

FText UMetaHumanCharacterEditorDCCExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("DCCExportToolName", "DCC Export");
}

FText UMetaHumanCharacterEditorDCCExportTool::GetExportButtonText() const
{
	return LOCTEXT("DCCExportButtonText", "Export DCC Package");
}

bool UMetaHumanCharacterEditorDCCExportTool::CanExport(FText& OutErrorMsg) const
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();

	if (!Subsystem || !IsValid(Character))
	{
		return false;
	}

	if (Subsystem->GetRiggingState(Character) != EMetaHumanCharacterRigState::Rigged)
	{
		OutErrorMsg = LOCTEXT("ExportDisabled_NotRigged", "Character is not rigged. Create a rig before exporting.");
		return false;
	}

	if (!Character->HasHighResolutionTextures())
	{
		OutErrorMsg = LOCTEXT("ExportDisabled_NoHighResTextures", "The Character is missing textures, use Download Texture Sources to create them before exporting.");
		return false;
	}

	// DCCExportTool should only have UMetaHumanCharacterEditorDCCExportProperties
	const UMetaHumanCharacterEditorDCCExportProperties* DCCExportProperties = CastChecked<UMetaHumanCharacterEditorDCCExportProperties>(GetExportProperties());
	if (DCCExportProperties->ExternalPath.Path.IsEmpty())
	{
		OutErrorMsg = LOCTEXT("NoExternalPath", "Please specify an external path for the DCC export.");
		return false;
	}

	return true;
}

void UMetaHumanCharacterEditorDCCExportTool::Export() const
{
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	if (!Character)
	{
		return;
	}

	const UMetaHumanCharacterEditorDCCExportProperties* DCCExportProperties = Cast<UMetaHumanCharacterEditorDCCExportProperties>(GetExportProperties());
	if (!DCCExportProperties)
	{
		return;
	}

	FMetaHumanCharacterEditorDCCExportParameters ExportParams;
	ExportParams.OutputFolderPath = DCCExportProperties->ExternalPath.Path;
	ExportParams.bBakeFaceMakeup = DCCExportProperties->bBakeMakeUp;
	ExportParams.bExportZipFile = DCCExportProperties->bCompressInZipFile;
	ExportParams.ArchiveName = DCCExportProperties->ArchiveName;

	FMetaHumanCharacterEditorDCCExport::ExportCharacterForDCC(Character, ExportParams);
}

// DNA Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorDNAExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorDNAExportProperties>(this);
}

FText UMetaHumanCharacterEditorDNAExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("DNAExportToolName", "DNA Export");
}

FText UMetaHumanCharacterEditorDNAExportTool::GetExportButtonText() const
{
	return LOCTEXT("DNAExportButtonText", "Export DNA");
}

// Geometry Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorGeometryExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorGeometryExportProperties>(this);
}

FText UMetaHumanCharacterEditorGeometryExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("GeometryExportToolName", "Geometry Export");
}

FText UMetaHumanCharacterEditorGeometryExportTool::GetExportButtonText() const
{
	return LOCTEXT("GeometryExportButtonText", "Export Geometry");
}

// Materials Export

UInteractiveToolPropertySet* UMetaHumanCharacterEditorMaterialsExportTool::CreateExportProperties()
{
	return NewObject<UMetaHumanCharacterEditorMaterialsExportProperties>(this);
}

FText UMetaHumanCharacterEditorMaterialsExportTool::GetExportToolDisplayName() const
{
	return LOCTEXT("MaterialsExportToolName", "Materials Export");
}

FText UMetaHumanCharacterEditorMaterialsExportTool::GetExportButtonText() const
{
	return LOCTEXT("MaterialsExportButtonText", "Export Materials");
}

#undef LOCTEXT_NAMESPACE
