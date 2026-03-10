// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreActions/SubsonicAction_GeneratorSource.h"

#include "CoreEventSubscribers/SubsonicGeneratorSourceSubscriber.h"
#include "IAudioMixerGeneratorSource.h"
#include "SubsonicHandles.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_GeneratorSourcePlay::Execute(const FSubsonicExecutor& InExecutor, const FActionHandle& InHandle) const
	{
		if (Sound == nullptr)
		{
			return;
		}

		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = ScopeKey.FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>())
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->PlaySound(Name, *Sound);
				break;

			case ESubsonicExecutionScope::Collection:
				GeneratorSourceSubscriber->PlaySound(InHandle.Event.Collection, Name, *Sound);
				break;

			case ESubsonicExecutionScope::Event:
				GeneratorSourceSubscriber->PlaySound(InHandle.Event, Name, *Sound);
				break;

			case ESubsonicExecutionScope::Action:
				GeneratorSourceSubscriber->PlaySound(InHandle, Name, *Sound);
				break;

			default:
				checkNoEntry();
			}
		}
	}

	void FSubsonicEventAction_GeneratorSourceStop::Execute(const FSubsonicExecutor& InExecutor, const FActionHandle& InHandle) const
	{
		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = ScopeKey.FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>())
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->StopSound(Name);
				break;

			case ESubsonicExecutionScope::Collection:
				GeneratorSourceSubscriber->StopSound(InHandle.Event.Collection, Name);
				break;

			case ESubsonicExecutionScope::Event:
				GeneratorSourceSubscriber->StopSound(InHandle.Event, Name);
				break;

			case ESubsonicExecutionScope::Action:
				GeneratorSourceSubscriber->StopSound(InHandle, Name);
				break;

			default:
				checkNoEntry();
			}
		}
	}
}