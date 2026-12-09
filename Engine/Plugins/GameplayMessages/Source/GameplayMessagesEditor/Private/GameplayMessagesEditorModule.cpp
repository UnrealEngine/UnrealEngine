// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "GameplayTagsEditorModule.h"

class FGameplayMessagesEditorModule
	: public IModuleInterface
{
public:
	virtual void StartupModule() override 
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		PropertyModule.RegisterCustomPropertyTypeLayout(TEXT("EventMessageTag"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FGameplayTagCustomizationPublic::MakeInstance));
	}
};

IMPLEMENT_MODULE(FGameplayMessagesEditorModule, GameplayMessagesEditor);
