// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetRegistration.h"

class FNavigationSystemEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		EditorSubsystemToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(UNavigationEditorSubsystem::StaticClass());
	}

	virtual void ShutdownModule() override
	{
		EditorSubsystemToolsetRegistration.Reset();
	}

private:
	TUniquePtr<UE::Toolset::FToolsetRegistration> EditorSubsystemToolsetRegistration;
};

IMPLEMENT_MODULE(FNavigationSystemEditorModule, NavigationSystemEditor)
