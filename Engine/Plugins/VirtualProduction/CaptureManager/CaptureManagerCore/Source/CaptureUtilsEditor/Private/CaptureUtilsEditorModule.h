// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

class FCaptureAsyncCallTracker;

class FCaptureUtilsEditorModule : public IModuleInterface
{
public:
	FCaptureUtilsEditorModule();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** The loaded module, or null. Game thread. */
	static FCaptureUtilsEditorModule* Get();

	/** The async calls still running, canceled and waited for before the engine exits. */
	const TSharedRef<FCaptureAsyncCallTracker>& GetAsyncCallTracker() const
	{
		return AsyncCallTracker;
	}

private:
	void OnEnginePreExit();

	TSharedRef<FCaptureAsyncCallTracker> AsyncCallTracker;
};
