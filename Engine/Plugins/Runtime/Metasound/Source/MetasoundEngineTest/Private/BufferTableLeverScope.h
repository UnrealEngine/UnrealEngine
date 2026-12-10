// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/IConsoleManager.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Misc/ScopedCVar.h"

namespace Metasound::EngineTest
{
	// Turns au.AudioBuffer.UseTable on for a test. The lever is off by default, so a test that wants
	// buffer lifetimes has to ask; skipping instead would leave it green while checking nothing.
	//
	// Construct it before the generator and keep it alive for the whole test - the lever is read at
	// construction and again on every Reset.
	class FScopedBufferTableLever
	{
	public:
		explicit FScopedBufferTableLever(int32 InValue)
		{
			// Only built when the cvar exists, so IsValid() can answer instead of FScopedCVar ensuring.
			if (IConsoleManager::Get().FindConsoleVariable(LeverName) != nullptr)
			{
				Lever.Emplace(LeverName, InValue, "FScopedBufferTableLever");
			}
		}

		FScopedBufferTableLever(const FScopedBufferTableLever&) = delete;
		FScopedBufferTableLever& operator=(const FScopedBufferTableLever&) = delete;

		// False when the cvar could not be found, which means the module holding it never loaded.
		bool IsValid() const
		{
			return Lever.IsSet();
		}

	private:
		static constexpr const TCHAR* LeverName = TEXT("au.AudioBuffer.UseTable");

		TOptional<FScopedCVar<int32>> Lever;
	};
}
