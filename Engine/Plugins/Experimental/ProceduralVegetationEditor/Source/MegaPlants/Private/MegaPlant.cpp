// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlant.h"
#include "Nodes/PCGMegaPlantFoliage.h"
#include "Nodes/PCGMegaPlantGravity.h"
#include "Nodes/PCGMegaPlantMesher.h"
#include "Nodes/PCGMegaPlantRecipeLoad.h"
#include "Nodes/PCGMegaPlantOutput.h"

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

void UMegaPlant::CreateGraph(const UMegaPlantGraph* InGraph /*= nullptr*/)
{
	if (InGraph)
	{
		Graph = DuplicateObject(InGraph, this);
	}
	else
	{
		Graph = NewObject<UMegaPlantGraph>(this, UMegaPlantGraph::StaticClass());
	}
}

#if WITH_EDITOR
void UMegaPlant::CreateGraphFromRecipe(const TObjectPtr<UMegaPlantRecipeDataAsset> Recipe)
{
	Graph = NewObject<UMegaPlantGraph>(this, UMegaPlantGraph::StaticClass());

	UPCGSettings* DefaultNodeSettings = nullptr;

	UPCGMegaPlantRecipeLoadSettings* RecipeLoadNodeSettings = NewObject<UPCGMegaPlantRecipeLoadSettings>(Graph);
	RecipeLoadNodeSettings->RecipeDataAsset = Recipe;
	UPCGNode* RecipeLoadNode = Graph->AddNodeCopy(RecipeLoadNodeSettings, DefaultNodeSettings);

	FInt32Vector2 Position(0, 300);

	RecipeLoadNode->SetNodePosition(Position.X, Position.Y);
	Position.X += 100;

	for (const auto& [VariantName, VariantData] : Recipe->Variants)
	{
		const UPCGMegaPlantGravitySettings* GravityNodeSettings = NewObject<UPCGMegaPlantGravitySettings>(Graph);
		const UPCGMegaPlantMesherSettings* MesherNodeSettings = NewObject<UPCGMegaPlantMesherSettings>(Graph);
		const UPCGMegaPlantFoliageSettings* FoliageNodeSettings = NewObject<UPCGMegaPlantFoliageSettings>(Graph);
		UPCGMegaPlantOutputSettings* OutputNodeSettings = NewObject<UPCGMegaPlantOutputSettings>(Graph);
		FString MeshName = *VariantName;
		SanitizeFolderName(MeshName);
		OutputNodeSettings->ExportSettings.MeshName = *MeshName;

		UPCGNode* GravityNode = Graph->AddNodeCopy(GravityNodeSettings, DefaultNodeSettings);
		UPCGNode* MesherNode = Graph->AddNodeCopy(MesherNodeSettings, DefaultNodeSettings);
		UPCGNode* FoliageNode = Graph->AddNodeCopy(FoliageNodeSettings, DefaultNodeSettings);
		UPCGNode* OutputNode = Graph->AddNodeCopy(OutputNodeSettings, DefaultNodeSettings);

		OutputNode->NodeTitle = *VariantName;

		RecipeLoadNode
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
