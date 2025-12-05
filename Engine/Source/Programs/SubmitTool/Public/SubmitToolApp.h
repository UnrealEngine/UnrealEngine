// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"

class ISTSourceControlService;
struct FSCCommand;

/**
 * Run the SubmitTool .
 */
int RunSubmitTool(const TCHAR* Commandline);
UE::Tasks::TTask<TSharedRef<FSCCommand>> SyncUpConfigFiles(const TSharedPtr<ISTSourceControlService>& InSourceControlService);
FString GetUserPrefsPath();
