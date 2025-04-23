// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataLinkGraphFactory.h"
#include "AssetTypeCategories.h"
#include "DataLinkEdGraph.h"
#include "DataLinkEdGraphSchema.h"
#include "DataLinkGraph.h"
#include "Kismet2/BlueprintEditorUtils.h"

UDataLinkGraphFactory::UDataLinkGraphFactory()
{
	SupportedClass = UDataLinkGraph::StaticClass();
	bCreateNew = true;
	bEditorImport = false;
	bEditAfterNew = true;
}

uint32 UDataLinkGraphFactory::GetMenuCategories() const
{
	return EAssetTypeCategories::Misc;
}

UObject* UDataLinkGraphFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InWarn)
{
	if (!ensure(SupportedClass == InClass))
	{
		return nullptr;
	}

	UDataLinkGraph* DataLinkGraph = NewObject<UDataLinkGraph>(InParent, InName, InFlags);
	check(DataLinkGraph);

	DataLinkGraph->EdGraph = FBlueprintEditorUtils::CreateNewGraph(DataLinkGraph
		, NAME_None
		, UDataLinkEdGraph::StaticClass()
		, UDataLinkEdGraphSchema::StaticClass());
	check(DataLinkGraph->EdGraph);

	const UEdGraphSchema* Schema = DataLinkGraph->EdGraph->GetSchema();
	check(Schema);
	Schema->CreateDefaultNodesForGraph(*DataLinkGraph->EdGraph);

	return DataLinkGraph;
}
