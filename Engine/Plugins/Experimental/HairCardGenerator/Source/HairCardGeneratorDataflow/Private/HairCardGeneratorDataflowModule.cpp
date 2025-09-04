// Copyright Epic Games, Inc. All Rights Reserved.

#include "HairCardGeneratorDataflowModule.h"
#include "GenerateCardsClumpsNode.h"
#include "BuildCardsSettingsNode.h"
#include "GenerateCardsGeometryNode.h"
#include "GenerateCardsTexturesNode.h"
#include "CardsAssetTerminalNode.h"
#include "HairCardDataflowRendering.h"
#include "Modules/ModuleManager.h"
#include "HairStrandsFactory.h"

#define LOCTEXT_NAMESPACE "HairCardGeneratorDataflow"

void FHairCardGeneratorDataflowModule::StartupModule()
{
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGenerateCardsClumpsNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGenerateCardsGeometryNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FGenerateCardsTexturesNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FBuildCardsSettingsNode);
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCardsAssetTerminalNode);

	UE::CardGen::Private::RegisterRenderingCallbacks();
	UE::Groom::RegisterGroomDataflowTemplate({ "SelectCardsDataflowTemplate", "Cards Dataflow", "Add a Dataflow with a cards generation.", "/HairCardGenerator/Dataflow/DF_GroomCardsTemplate.DF_GroomCardsTemplate", false });
}

void FHairCardGeneratorDataflowModule::ShutdownModule()
{
	UE::CardGen::Private::DeregisterRenderingCallbacks();

	UE::Groom::UnregisterGroomDataflowTemplate("SelectCardsDataflowTemplate");
}

IMPLEMENT_MODULE(FHairCardGeneratorDataflowModule, HairCardGeneratorDataflow)

#undef LOCTEXT_NAMESPACE
