// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaClonerActorTool.h"
#include "AvaEffectorsEditorCommands.h"
#include "Builders/AvaInteractiveToolsToolBuilder.h"
#include "Cloner/CEClonerActor.h"
#include "Cloner/CEClonerActorFactory.h"
#include "Cloner/CEClonerComponent.h"

UAvaClonerActorTool::UAvaClonerActorTool()
{
	ActorClass = ACEClonerActor::StaticClass();
}

void UAvaClonerActorTool::OnRegisterTool(IAvalancheInteractiveToolsModule* InAITModule)
{
	Super::OnRegisterTool(InAITModule);

	// Register commands here, subsystem is init
	FAvaEffectorsEditorCommands::Register();

	const FString ToolIdentifier = TEXT("Clone Actor Tool ");
	for (const TPair<FName, TSharedPtr<FUICommandInfo>>& ClonerCommandPair : FAvaEffectorsEditorCommands::Get().Tool_Actor_Cloners)
	{
		FAvaInteractiveToolsToolParameters ToolParameters =
		{
			ClonerCommandPair.Value,
			ToolIdentifier + ClonerCommandPair.Key.ToString(),
			3000,
			FAvalancheInteractiveToolsCreateBuilder::CreateLambda(
				[](UEdMode* InEdMode)
				{
					return UAvaInteractiveToolsToolBuilder::CreateToolBuilder<UAvaClonerActorTool>(InEdMode);
				}),
			ActorClass,
			CreateActorFactory<UCEClonerActorFactory>(),
			FText::FromString(ClonerCommandPair.Key.ToString()),
		};

		InAITModule->RegisterTool(IAvalancheInteractiveToolsModule::CategoryNameCloner, MoveTemp(ToolParameters));
	}
}

void UAvaClonerActorTool::OnActorSpawned(AActor* InActor)
{
	Super::OnActorSpawned(InActor);

	if (const ACEClonerActor* ClonerActor = Cast<ACEClonerActor>(InActor))
	{
		const FAvaInteractiveToolsToolParameters* ActiveTool = GetActiveToolParameters();

		if (ActiveTool && ActiveTool->Label.IsSet())
		{
			ClonerActor->GetClonerComponent()->SetLayoutName(FName(ActiveTool->Label.GetValue().ToString()));
		}
	}
}
