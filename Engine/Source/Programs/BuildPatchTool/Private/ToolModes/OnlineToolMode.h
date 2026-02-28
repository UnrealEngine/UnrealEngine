// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Interfaces/ToolMode.h"
#include "Interfaces/IBuildPatchServicesModule.h"

class IBuildPatchOnlineMcp;

namespace BuildPatchTool
{
	class FOnlineToolModeFactory
	{
	public:
		static IToolMode* Create(const FString& ToolModeValue, const BuildPatchTool::FToolModeConfiguration&);
		static IToolMode* CreateGenericHelpMode(const TCHAR* CommandLine);
	};
}