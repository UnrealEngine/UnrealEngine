// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "TestCommon/Initialization.h"

#include "TestRunner.h"

#if WITH_ENGINE
#include "Logging/LogScopedVerbosityOverride.h"
#include "SlateGlobals.h"
#include "Styling/SlateWidgetStyleContainerBase.h"
#endif

#if WITH_VERSE_VM
#include "AutoRTFM/AutoRTFMUE.h"
#include "VerseVM/VVMVerse.h"
#include "VerseVM/VVMWriteBarrier.h"
#endif

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
#if WITH_ENGINE
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlate, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSlateStyle, ELogVerbosity::Error);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogUObjectGlobals, ELogVerbosity::Fatal);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogStreaming, ELogVerbosity::Error);
#endif

	InitAll(true, true);

#if WITH_VERSE_VM
	// Tests that run VM code paths inside AutoRTFM::Transact need the runtime set up the same way LaunchEngineLoop does it.
	UE_AUTORTFM_OPEN
	{
		AutoRTFM::InitializeForUE(Verse::RollbackAutoRTFMWrite);
	};

	// Unlike the real engine (LaunchEngineLoop.cpp's PreInit), this generic LLT bootstrap never
	// claims/releases a paired Verse context for the game thread, which otherwise leaves the
	// thread-local context LiveAndInUse and crashes at TLS-destructor time on process exit.
	Verse::VerseVM::Startup();
#endif
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
#if WITH_VERSE_VM
	Verse::VerseVM::Shutdown();

	UE_AUTORTFM_OPEN
	{
		AutoRTFM::Shutdown();
	};
#endif

	CleanupAll();
}

LLT_MAIN