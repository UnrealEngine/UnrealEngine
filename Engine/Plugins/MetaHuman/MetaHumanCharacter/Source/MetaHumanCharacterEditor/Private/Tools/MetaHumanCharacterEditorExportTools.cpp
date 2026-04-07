// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorExportTools.h"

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
