// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAppMain.h"
#include "LaunchEngineLoop.h"
#include "UnixCommonStartup.h"

int main(int argc, char* argv[])
{
	// As the engine's own Linux launcher: the common Unix startup, then the engine's exit handling.
	return CommonUnixMain(argc, argv, &RunEditorApp, &FEngineLoop::AppExit);
}
