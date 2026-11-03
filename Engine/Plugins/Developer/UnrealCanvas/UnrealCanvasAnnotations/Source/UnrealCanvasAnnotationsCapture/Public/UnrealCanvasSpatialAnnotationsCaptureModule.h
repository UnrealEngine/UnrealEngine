// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

UNREALCANVASANNOTATIONSCAPTURE_API DECLARE_LOG_CATEGORY_EXTERN(LogUnrealCanvasSpatialAnnotationsCapture, Log, All);

class FUnrealCanvasSpatialAnnotationsCaptureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
