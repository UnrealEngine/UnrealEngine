// Copyright Epic Games, Inc. All Rights Reserved.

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
