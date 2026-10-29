// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureUtilsEditorModule.h"

#include "CaptureAsyncCallTracker.h"

#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

FCaptureUtilsEditorModule::FCaptureUtilsEditorModule()
	: AsyncCallTracker(MakeShared<FCaptureAsyncCallTracker>())
{
}

void FCaptureUtilsEditorModule::StartupModule()
{
	// Before the exit destroys every UObject, which running workers still use.
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FCaptureUtilsEditorModule::OnEnginePreExit);
}

void FCaptureUtilsEditorModule::ShutdownModule()
{
	FCoreDelegates::OnEnginePreExit.RemoveAll(this);
}

FCaptureUtilsEditorModule* FCaptureUtilsEditorModule::Get()
{
	return FModuleManager::GetModulePtr<FCaptureUtilsEditorModule>(TEXT("CaptureUtilsEditor"));
}

void FCaptureUtilsEditorModule::OnEnginePreExit()
{
	AsyncCallTracker->CancelAllAndWait();
}

IMPLEMENT_MODULE(FCaptureUtilsEditorModule, CaptureUtilsEditor);
