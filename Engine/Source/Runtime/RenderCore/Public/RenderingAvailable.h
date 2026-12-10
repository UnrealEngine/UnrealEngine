// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreTypes.h"
#include "Misc/DelayedAutoRegister.h"
#include "RenderingThread.h"
#include "Templates/Function.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectIterator.h"

namespace UE::RenderCore
{
	/**
	 * Subscribes Handler to one phase of FCoreRenderDelegates::GetOnRenderingAvailable.
	 * Construct as a file-scope static, or as a private static member when Handler needs private access.
	 */
	struct FOnRenderingAvailableRegistration : public FDelayedAutoRegisterHelper
	{
		FOnRenderingAvailableRegistration(ERenderingAvailablePhase Phase, TFunction<void()> Handler)
			: FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::ObjectSystemReady, [Phase, Handler = MoveTemp(Handler)]()
			{
				FCoreRenderDelegates::GetOnRenderingAvailable().AddLambda([Phase, Handler](ERenderingAvailablePhase BroadcastPhase)
				{
					if (BroadcastPhase == Phase)
					{
						Handler();
					}
				});
			})
		{
		}
	};

	/** Calls Redo on every live object of class T, skipping templates and objects being destroyed. */
	template<typename T, typename RedoType>
	void RedoForAllObjects(RedoType&& Redo)
	{
		for (TObjectIterator<T> It(RF_ClassDefaultObject | RF_BeginDestroyed, EInternalObjectFlags::Garbage); It; ++It)
		{
			if (!It->IsTemplate())
			{
				Redo(**It);
			}
		}
	}
}

#endif // WITH_EDITOR
