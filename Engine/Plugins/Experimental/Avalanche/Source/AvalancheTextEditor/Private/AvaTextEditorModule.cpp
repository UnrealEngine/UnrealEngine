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
#include "Extensions/Text3DDefaultMaterialExtension.h"
#include "Framework/Application/SlateApplication.h"
#include "IAvalancheComponentVisualizersModule.h"
#include "IDynamicMaterialEditorModule.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Text3DActor.h"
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
	const TArray<UClass*> RegisterClasses
	{
		AText3DActor::StaticClass(),
		AAvaTextActor::StaticClass(),
	};

	/**
	 * Customize Text actor to only show material extension materials instead of all character slots
	 */
	for (UClass* RegisterClass : RegisterClasses)
	{
		IDynamicMaterialEditorModule::Get().RegisterCustomMaterialPropertyGenerator(
			RegisterClass,
			FDMGetObjectMaterialPropertiesDelegate::CreateLambda(
				[](UObject* InObject)
				{
					const UClass* MaterialExtensionClass = UText3DDefaultMaterialExtension::StaticClass();
					static TArray<FProperty*> Text3DProperties =
					{
						MaterialExtensionClass->FindPropertyByName("FrontMaterial"),
						MaterialExtensionClass->FindPropertyByName("BevelMaterial"),
						MaterialExtensionClass->FindPropertyByName("ExtrudeMaterial"),
						MaterialExtensionClass->FindPropertyByName("BackMaterial")
					};

					TArray<FDMObjectMaterialProperty> Properties;

					if (const AActor* TextActor = Cast<AActor>(InObject))
					{
						if (const UText3DComponent* TextComponent = TextActor->FindComponentByClass<UText3DComponent>())
						{
							if (UText3DDefaultMaterialExtension* MaterialExtension = TextComponent->GetCastedMaterialExtension<UText3DDefaultMaterialExtension>())
							{
								Properties.Reserve(Text3DProperties.Num());

								for (FProperty* Property : Text3DProperties)
								{
									if (Property)
									{
										Properties.Emplace(MaterialExtension, Property);
									}

									if (MaterialExtension->GetUseSingleMaterial())
									{
										break;
									}
								}
							}
						}
					}

					return Properties;
				}
			)
		);
	}
}

IMPLEMENT_MODULE(FAvaTextEditorModule, AvalancheTextEditor)
