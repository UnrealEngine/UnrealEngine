// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "RenderingThread.h"
#include "Templates/Function.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectIterator.h"

namespace UE::RenderCore
{
	/**
	 * Subscribes Handler to one phase of FCoreRenderDelegates::GetOnRenderingAvailable.
	 * Construct as a file-scope static, a private static member, or a default-constructed member bound later via Bind() / RunWhenAvailable().
	 */
	struct FOnRenderingAvailableRegistration
	{
		FOnRenderingAvailableRegistration() = default;

		/**
		 * Binds immediately rather than through FDelayedAutoRegisterHelper, which keeps its callback with no way to cancel it: a
		 * registration destroyed before that callback ran would be written through and called into after it was freed. The
		 * delegate is a function-local static, so binding during static initialization is safe.
		 */
		FOnRenderingAvailableRegistration(ERenderingAvailablePhase Phase, TFunction<void()> Handler)
		{
			Bind(Phase, MoveTemp(Handler));
		}

		/**
		 * Unbinds so a module or object destroyed mid-session leaves no callback into freed code or state. The delegate is never
		 * destroyed, so this is safe during static destruction too.
		 */
		~FOnRenderingAvailableRegistration()
		{
			Reset();
		}

		/** Subscribes Handler to Phase, replacing any prior binding on this registration. */
		void Bind(ERenderingAvailablePhase Phase, TFunction<void()> Handler)
		{
			Reset();
			Handle = FCoreRenderDelegates::GetOnRenderingAvailable().AddLambda([Phase, Handler = MoveTemp(Handler)](ERenderingAvailablePhase BroadcastPhase)
			{
				if (BroadcastPhase == Phase)
				{
					Handler();
				}
			});
		}

		/**
		 * Runs Handler immediately if rendering was available from startup or a late bring-up has already broadcast Phase,
		 * otherwise subscribes it to Phase so normal startup and late rendering bring-up share a single code path.
		 */
		void RunWhenAvailable(ERenderingAvailablePhase Phase, TFunction<void()> Handler)
		{
			if (FCoreRenderDelegates::IsRenderingAvailable(Phase))
			{
				Handler();
			}
			else
			{
				Bind(Phase, MoveTemp(Handler));
			}
		}

		/** Unbinds if bound. Safe to call multiple times. */
		void Reset()
		{
			if (Handle.IsValid())
			{
				FCoreRenderDelegates::GetOnRenderingAvailable().Remove(Handle);
				Handle.Reset();
			}
		}

		bool IsBound() const
		{
			return Handle.IsValid();
		}

		UE_NONCOPYABLE(FOnRenderingAvailableRegistration);

	private:
		FDelegateHandle Handle;
	};

	/**
	 * Calls Redo on every live object of class T, skipping templates, objects being destroyed, objects that have not yet
	 * finished PostLoad, and objects still being loaded asynchronously, whose own load finishes the setup.
	 */
	template<typename T, typename RedoType>
	void RedoForAllObjects(RedoType&& Redo)
	{
		for (TObjectIterator<T> It(RF_ClassDefaultObject | RF_BeginDestroyed | RF_NeedPostLoad, EInternalObjectFlags::Garbage | EInternalObjectFlags::Async); It; ++It)
		{
			if (!It->IsTemplate())
			{
				Redo(**It);
			}
		}
	}
}

#endif // WITH_EDITOR
