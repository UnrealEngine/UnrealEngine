// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardActions/SubsonicAction_GeneratorSource.h"

#include "IAudioMixerGeneratorSource.h"
#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"

namespace UE::Subsonic
{
	void FSubsonicEventAction_GeneratorSourcePlay::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle) const
	{
		using namespace UE::Subsonic::Core;

		if (Sound == nullptr)
		{
			return;
		}

		// Merge authored params (lowest priority) with trigger-time params from the executor.
		FSubsonicParameterStore MergedParams = Parameters;
		MergedParams.MergeFrom(InExecutor.GetParameters());

		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
		{
			switch (Scope)
			{
			case ESubsonicExecutionScope::Global:
				GeneratorSourceSubscriber->PlaySound(Name, *Sound, MergedParams);
				break;

			case ESubsonicExecutionScope::Collection:
				GeneratorSourceSubscriber->PlaySound(InHandle.Event.Collection, Name, *Sound, MergedParams);
				break;

			case ESubsonicExecutionScope::Event:
				GeneratorSourceSubscriber->PlaySound(InHandle.Event, Name, *Sound, MergedParams);
				break;

			case ESubsonicExecutionScope::Action:
				GeneratorSourceSubscriber->PlaySound(InHandle, Name, *Sound, MergedParams);
				break;

			default:
				checkNoEntry();
			}
		}
	}

	void FSubsonicEventAction_GeneratorSourceStop::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle) const
	{
		using namespace UE::Subsonic::Core;

		const FActionScopeKey ScopeKey(InExecutor, InHandle);
		if (USubsonicGeneratorSourceSubscriber* GeneratorSourceSubscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey))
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
} // namespace UE::Subsonic