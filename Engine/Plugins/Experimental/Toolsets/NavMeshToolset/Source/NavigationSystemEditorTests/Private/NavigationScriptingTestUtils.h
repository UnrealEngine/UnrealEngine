// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

class ANavMeshBoundsVolume;
class UNavigationSystemV1;
class UWorld;
struct FNavigationBounds;

namespace UE::Navigation::ScriptingTestUtils
{

// One editor frame, for tests that tick the navigation system and the core ticker by hand.
constexpr float TickDeltaSeconds = 0.016f;

// The bounds NavSys has registered for Volume, null until its registration is applied on a tick.
const FNavigationBounds* FindVolumeBounds(TNotNull<const UNavigationSystemV1*> NavSys, TNotNull<const ANavMeshBoundsVolume*> Volume);

// Removes every lock a navigation system starts with, without a rebuild; a test environment does this once for the system it
// creates, and again for a system it replaces mid-test.
void ReleaseAllBuildLocks(TNotNull<UNavigationSystemV1*> NavSys);

// A game world without a navigation system, destroyed with the scope.
struct FScopedBlankWorld
{
	// raw: UWorld::CreateWorld roots the world and the destructor unroots it, so it is not collected while the guard lives
	UWorld* World = nullptr;

	explicit FScopedBlankWorld(const TCHAR* Name);
	~FScopedBlankWorld();
	FScopedBlankWorld(const FScopedBlankWorld&) = delete;
	FScopedBlankWorld& operator=(const FScopedBlankWorld&) = delete;
};

// A world that has been cleaned up but is still a valid object, released with the scope. DestroyWorld would clean it up a second
// time and warn, so the destructor unroots it and marks its objects for kill instead.
struct FScopedCleanedUpWorld
{
	// raw: UWorld::CreateWorld roots the world and the destructor unroots it, so it is not collected while the guard lives
	UWorld* World = nullptr;

	FScopedCleanedUpWorld(EWorldType::Type WorldType, const TCHAR* Name);
	~FScopedCleanedUpWorld();
	FScopedCleanedUpWorld(const FScopedCleanedUpWorld&) = delete;
	FScopedCleanedUpWorld& operator=(const FScopedCleanedUpWorld&) = delete;
};

// An editor world created without InitWorld, released with the scope as FScopedCleanedUpWorld releases its world: DestroyWorld
// expects an initialized world.
struct FScopedUninitializedWorld
{
	// raw: UWorld::CreateWorld roots the world and the destructor unroots it, so it is not collected while the guard lives
	UWorld* World = nullptr;

	explicit FScopedUninitializedWorld(const TCHAR* Name);
	~FScopedUninitializedWorld();
	FScopedUninitializedWorld(const FScopedUninitializedWorld&) = delete;
	FScopedUninitializedWorld& operator=(const FScopedUninitializedWorld&) = delete;
};

enum class EPythonTestOutcome : uint8
{
	Unset,
	Passed,
	Failed,		// Script raised, failed to compile or exited; Test already carries the reason as an error
	Skipped,	// Python could not run (plugin not loaded, or Python disabled); Test carries an info line
};

// Runs Script through the Python plugin's `py` exec command. Script asserts with plain `assert`. A Skipped outcome is not
// a failure: the C++ half of each test still runs, and EngineTest enables the plugin so the nightly run covers Python.
// The plugin is reached through the console so this module does not depend on it.
EPythonTestOutcome RunPython(FAutomationTestBase& Test, const FString& Script);

// Runs Func with a script frame and returns the captured script error, empty when none was raised. A direct native call
// without a frame captures nothing.
FString CaptureScriptError(TFunction<void()>&& Func);

} // namespace UE::Navigation::ScriptingTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
