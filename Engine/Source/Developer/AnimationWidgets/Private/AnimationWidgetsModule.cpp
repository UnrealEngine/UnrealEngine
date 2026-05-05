// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/IConsoleManager.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FAnimationWidgetsModule
	: public IModuleInterface
{
public:

	// IModuleInterface interface

	virtual void StartupModule() override { }
	virtual void ShutdownModule() override { }
};


IMPLEMENT_MODULE(FAnimationWidgetsModule, AnimationWidgets);

ANIMATIONWIDGETS_API TAutoConsoleVariable<bool> CVarAnimationWidgetsLUFView(
	TEXT("AnimationWidgets.LUFView"),
	false,
	TEXT("Enable LUF view mode for SAdvancedRotationInputBox and SAdvancedTransformInputBox ")
	TEXT("when the global coordinate system is LUF."),
	ECVF_Default);
