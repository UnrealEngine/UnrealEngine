// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProceduralVegetationLink.h"
#include "Nodes/PVFoliagePaletteSettings.h"
#include "Nodes/PVGravitySettings.h"
#include "Nodes/PVMeshBuilderSettings.h"
#include "Nodes/PVPresetLoaderSettings.h"
#include "Nodes/PVOutputSettings.h"
#include "MegaSeedDataAsset.h"

void SanitizeFolderName(FString& FolderName)
{
	const TCHAR* InvalidChar = INVALID_OBJECTPATH_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS;

	while (*InvalidChar)
	{
		FolderName.ReplaceCharInline(*InvalidChar, TCHAR('_'), ESearchCase::CaseSensitive);
		++InvalidChar;
	}

	FolderName.ReplaceCharInline('/', TCHAR('_'), ESearchCase::CaseSensitive);
}

void UProceduralVegetation::CreateGraph(const UProceduralVegetationGraph* InGraph /*= nullptr*/)
{
	if (InGraph)
	{
		Graph = DuplicateObject(InGraph, this);
	}
	else
	{
		Graph = NewObject<UProceduralVegetationGraph>(this, UProceduralVegetationGraph::StaticClass());
	}
}

#if WITH_EDITOR
void UProceduralVegetation::CreateGraphFromMegaSeed(const TObjectPtr<UMegaSeedDataAsset> MegaSeedAsset)
{
	Graph = NewObject<UProceduralVegetationGraph>(this, UProceduralVegetationGraph::StaticClass());

	UPCGSettings* DefaultNodeSettings = nullptr;

	UPVPresetLoaderSettings* PresetLoaderSettings = NewObject<UPVPresetLoaderSettings>(Graph);
	PresetLoaderSettings->PresetDataAsset = MegaSeedAsset;
	UPCGNode* PresetLoaderNode = Graph->AddNodeCopy(PresetLoaderSettings, DefaultNodeSettings);

	FInt32Vector2 Position(0, 300);

	PresetLoaderNode->SetNodePosition(Position.X, Position.Y);
	Position.X += 100;

	for (const auto& [VariantName, VariantData] : MegaSeedAsset->Variants)
	{
		const UPVGravitySettings* GravitySettings = NewObject<UPVGravitySettings>(Graph);
		const UPVMeshBuilderSettings* MeshBuilderSettings = NewObject<UPVMeshBuilderSettings>(Graph);
		const UPVFoliagePaletteSettings* FoliagePaletteSettings = NewObject<UPVFoliagePaletteSettings>(Graph);
		UPVOutputSettings* OutputSettings = NewObject<UPVOutputSettings>(Graph);
		FString MeshName = *VariantName;
		SanitizeFolderName(MeshName);
		OutputSettings->ExportSettings.MeshName = *MeshName;

		UPCGNode* GravityNode = Graph->AddNodeCopy(GravitySettings, DefaultNodeSettings);
		UPCGNode* MeshBuilderNode = Graph->AddNodeCopy(MeshBuilderSettings, DefaultNodeSettings);
		UPCGNode* FoliagePaletteNode = Graph->AddNodeCopy(FoliagePaletteSettings, DefaultNodeSettings);
		UPCGNode* OutputNode = Graph->AddNodeCopy(OutputSettings, DefaultNodeSettings);

		OutputNode->NodeTitle = *VariantName;

		PresetLoaderNode
			->AddEdgeTo(*VariantName, GravityNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, MeshBuilderNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, FoliagePaletteNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, OutputNode, PCGPinConstants::DefaultInputLabel);

		GravityNode->SetNodePosition(Position.X + 200, Position.Y);
		MeshBuilderNode->SetNodePosition(Position.X + 400, Position.Y);
		FoliagePaletteNode->SetNodePosition(Position.X + 600, Position.Y);
		OutputNode->SetNodePosition(Position.X + 800, Position.Y);

		Position.Y += 150;
	}
}
#endif
