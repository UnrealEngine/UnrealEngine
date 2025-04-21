// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaTextEditorModule.h"

#include "AvaInteractiveToolsDelegates.h"
#include "AvaText3DComponent.h"
#include "AvaTextActor.h"
#include "AvaTextDefs.h"
#include "AvaTextEditorCommands.h"
#include "ColorPicker/AvaViewportColorPickerActorClassRegistry.h"
#include "ColorPicker/AvaViewportColorPickerAdapter.h"
#include "DMObjectMaterialProperty.h"
#include "Framework/Application/SlateApplication.h"
#include "IAvalancheComponentVisualizersModule.h"
#include "IDynamicMaterialEditorModule.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Visualizer/AvaTextVisualizer.h"

void FAvaTextEditorModule::StartupModule()
{
	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FAvaTextEditorModule::RegisterComponentVisualizers);

	FAvaTextEditorCommands::Register();

	RegisterDynamicMaterialPropertyGenerator();

	FAvaViewportColorPickerActorClassRegistry::RegisterDefaultClassAdapter<AAvaTextActor>();
}

void FAvaTextEditorModule::ShutdownModule()
{
	FCoreDelegates::OnPostEngineInit.RemoveAll(this);

	FAvaTextEditorCommands::Unregister();
}

void FAvaTextEditorModule::RegisterComponentVisualizers()
{
	if (FSlateApplication::IsInitialized())
	{
		IAvalancheComponentVisualizersModule& AvaComponentVisualizerModule = IAvalancheComponentVisualizersModule::Get();

		AvaComponentVisualizerModule.RegisterComponentVisualizer<UText3DComponent, FAvaTextVisualizer>(&Visualizers);
	}
}

void FAvaTextEditorModule::RegisterDynamicMaterialPropertyGenerator()
{
	IDynamicMaterialEditorModule::Get().RegisterCustomMaterialPropertyGenerator(
		AAvaTextActor::StaticClass(),
		FDMGetObjectMaterialPropertiesDelegate::CreateLambda(
			[](UObject* InObject)
			{
				static TArray<FProperty*> Text3DProperties = {
					UText3DComponent::StaticClass()->FindPropertyByName("FrontMaterial"),
					UText3DComponent::StaticClass()->FindPropertyByName("BevelMaterial"),
					UText3DComponent::StaticClass()->FindPropertyByName("ExtrudeMaterial"),
					UText3DComponent::StaticClass()->FindPropertyByName("BackMaterial")
				};

				TArray<FDMObjectMaterialProperty> Properties;

				if (AAvaTextActor* AvaTextActor = Cast<AAvaTextActor>(InObject))
				{
					if (UText3DComponent* TextComponent = AvaTextActor->GetText3DComponent())
					{
						Properties.Reserve(Text3DProperties.Num());

						for (FProperty* Property : Text3DProperties)
						{
							if (Property)
							{
								Properties.Emplace(TextComponent, Property);
							}
						}
					}
				}

				return Properties;
			}
		)
	);
}

IMPLEMENT_MODULE(FAvaTextEditorModule, AvalancheTextEditor)
