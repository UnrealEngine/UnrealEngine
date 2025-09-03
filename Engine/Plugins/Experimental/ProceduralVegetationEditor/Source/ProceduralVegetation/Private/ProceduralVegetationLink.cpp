// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProceduralVegetationLink.h"
#include "Nodes/PVPCGFoliage.h"
#include "Nodes/PVPCGGravity.h"
#include "Nodes/PVPCGMesher.h"
#include "Nodes/PVPCGMegaSeedLoad.h"
#include "Nodes/PVPCGOutput.h"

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

	UPVPCGMegaSeedLoadSettings* MegaSeedLoadNodeSettings = NewObject<UPVPCGMegaSeedLoadSettings>(Graph);
	MegaSeedLoadNodeSettings->MegaSeedDataAsset = MegaSeedAsset;
	UPCGNode* MegaSeedLoadNode = Graph->AddNodeCopy(MegaSeedLoadNodeSettings, DefaultNodeSettings);

	FInt32Vector2 Position(0, 300);

	MegaSeedLoadNode->SetNodePosition(Position.X, Position.Y);
	Position.X += 100;

	for (const auto& [VariantName, VariantData] : MegaSeedAsset->Variants)
	{
		const UPVPCGGravitySettings* GravityNodeSettings = NewObject<UPVPCGGravitySettings>(Graph);
		const UPVPCGMesherSettings* MesherNodeSettings = NewObject<UPVPCGMesherSettings>(Graph);
		const UPVPCGFoliageSettings* FoliageNodeSettings = NewObject<UPVPCGFoliageSettings>(Graph);
		UPVPCGOutputSettings* OutputNodeSettings = NewObject<UPVPCGOutputSettings>(Graph);
		FString MeshName = *VariantName;
		SanitizeFolderName(MeshName);
		OutputNodeSettings->ExportSettings.MeshName = *MeshName;

		UPCGNode* GravityNode = Graph->AddNodeCopy(GravityNodeSettings, DefaultNodeSettings);
		UPCGNode* MesherNode = Graph->AddNodeCopy(MesherNodeSettings, DefaultNodeSettings);
		UPCGNode* FoliageNode = Graph->AddNodeCopy(FoliageNodeSettings, DefaultNodeSettings);
		UPCGNode* OutputNode = Graph->AddNodeCopy(OutputNodeSettings, DefaultNodeSettings);

		OutputNode->NodeTitle = *VariantName;

		MegaSeedLoadNode
			->AddEdgeTo(*VariantName, GravityNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, MesherNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, FoliageNode, PCGPinConstants::DefaultInputLabel)
			->AddEdgeTo(PCGPinConstants::DefaultOutputLabel, OutputNode, PCGPinConstants::DefaultInputLabel);

		GravityNode->SetNodePosition(Position.X + 200, Position.Y);
		MesherNode->SetNodePosition(Position.X + 400, Position.Y);
		FoliageNode->SetNodePosition(Position.X + 600, Position.Y);
		OutputNode->SetNodePosition(Position.X + 800, Position.Y);

		Position.Y += 150;
	}
}
#endif
