// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SpatialMath/Transform.h"
#include "VerseLogging.h"
#include "VerseTransformStructCustomization.h"
#include "VerseVectorStructCustomization.h"

class FVerseSpatialMathEditorModule : public IModuleInterface
{
public:

	FName RegisteredCustomPropertyLayoutName;
	FName RegisteredVector3LayoutName;

	virtual void StartupModule() override
	{
		VERSE_LOGF(Verbose, "FVerseSpatialMathEditorModule::StartupModule");

		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		RegisteredCustomPropertyLayoutName = StaticStruct<FVTransform>()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(RegisteredCustomPropertyLayoutName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseTransformStructCustomization::MakeInstance));

		RegisteredVector3LayoutName = StaticStruct<FVVector3>()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(RegisteredVector3LayoutName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseVectorStructCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		VERSE_LOGF(Verbose, "FVerseSpatialMathEditorModule::ShutdownModule");

		if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomPropertyTypeLayout(RegisteredCustomPropertyLayoutName);
			PropertyModule.UnregisterCustomPropertyTypeLayout(RegisteredVector3LayoutName);
		}
	}
};

IMPLEMENT_MODULE(FVerseSpatialMathEditorModule, VerseSpatialMathEditor)
