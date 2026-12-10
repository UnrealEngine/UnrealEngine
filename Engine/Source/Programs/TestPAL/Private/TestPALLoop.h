// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

/** The program loop of one test mode: initialized on construction, exited on destruction. */
struct FTestPALLoop
{
	explicit FTestPALLoop(const TCHAR* CommandLine)
		: Context(CommandLine)
		, Loop(Context)
	{
		using namespace UE::MainLoop;
		AddProgramSteps(Loop);
		Loop.Init();
	}

	UE::MainLoop::FContext Context;
	UE::MainLoop::FLoop Loop;
};
