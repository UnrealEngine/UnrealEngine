// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

class IConsoleObject;

namespace UE::Doodle
{

class FEditorViewportIntegration;
class FToolboxViewportExtension;

class FEditorModule : public IModuleInterface
{
public:
    //~ Begin IModuleInterface
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
    //~ End IModuleInterface

private:
    void RegisterConsoleCommands();
    void UnregisterConsoleCommands();

    void RegisterDebugCanvasTab();
    void UnregisterDebugCanvasTab();

    void OpenDebugCanvasTab();

    /** Handles integrating the doodle editor canvas in editor viewports */
    TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration;

    /** Handles integrating actions to the doodle canvas toolbox in editor viewports */
    TSharedPtr<FToolboxViewportExtension> ToolboxViewportExtension;

    /** Registered console commands */
    TArray<IConsoleObject*> ConsoleCommands;
};

} // UE::Doodle
