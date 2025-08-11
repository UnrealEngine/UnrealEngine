// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaTickerActorTool.h"
#include "AvaEditorCommands.h"
#include "Builders/AvaInteractiveToolsToolBuilder.h"
#include "Framework/Ticker/AvaTickerActor.h"

UAvaTickerActorTool::UAvaTickerActorTool()
{
	ActorClass = AAvaTickerActor::StaticClass();
}

void UAvaTickerActorTool::OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule)
{
	Super::OnRegisterTool(InAITModule);

	FAvaInteractiveToolsToolParameters ToolParameters;
	ToolParameters.UICommand = FAvaEditorCommands::Get().TickerTool;
	ToolParameters.ToolIdentifier = TEXT("Motion Design Ticker Tool");
	ToolParameters.FactoryClass = ActorClass;
	ToolParameters.CreateBuilder.BindLambda(
		[](UEdMode* InEdMode)
		{
			return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaTickerActorTool>(InEdMode);
		});

	InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryNameActor, MoveTemp(ToolParameters));
}
