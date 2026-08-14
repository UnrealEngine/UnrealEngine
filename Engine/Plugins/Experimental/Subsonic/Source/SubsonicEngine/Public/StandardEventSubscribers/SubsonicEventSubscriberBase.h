// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicEventSubscriberInterface.h"
#include "AudioMixerEngineSubsystem.h"

#include "SubsonicEventSubscriberBase.generated.h"

#define UE_API SUBSONICENGINE_API


namespace UE::Subsonic
{
	// Forward Declarations
	class USubsonicSubsystem;

	/**
	 * Base for the objects that own the state actions manipulate -- audio components, generator
	 * sources, pending delayed events -- keyed by the executor scope that asked for it.
	 *
	 * Writing one. Deriving from UAudioMixerEngineSubsystem is what gives one instance per audio
	 * device, so there is no registration step: no .uplugin entry, no module startup call,
	 * declaring the class is enough. But Initialize and Deinitialize MUST chain to Super -- that is
	 * what reaches ISubsonicEventSubscriberInterface::Register and puts the subscriber in the
	 * registry's fan-out list. Omitting the chain produces a subscriber that compiles,
	 * instantiates, and receives nothing, with no warning. It is the most likely mistake.
	 *
	 * All six interface callbacks are optional and default to empty. OnExecutorUnregistered is the
	 * one to override in almost every case: it is the only reliable teardown signal for
	 * executor-scoped state, and a subscriber that skips it leaks for the process lifetime. Release
	 * scoped state with TSubscriberDataStore::Empty(ReleaseFunc) before chaining to
	 * Super::Deinitialize.
	 *
	 * Before writing one, check the state does not already belong somewhere: an existing
	 * subscriber, a local in Execute if it is per-fire, or a UPROPERTY on the action rebuilt in
	 * OnPostLoad if it is asset-derived. A new subscriber is one instance per device for the whole
	 * process.
	 *
	 * Actions reach a subscriber through FindDeviceSubsystem<T>(FExecutorScopeKey) in
	 * SubsonicDeviceUtils.h, which is null whenever the device cannot be resolved. Add
	 * FTickableGameObject for per-frame work, constructing with ETickableTickType::Never and
	 * switching in Initialize, and override IsTickableInEditor if the editor audition transport
	 * must exercise the path. Anything the audio render thread touches goes through a relay, never
	 * a direct call.
	 */
	UCLASS(MinimalAPI, Abstract)
		class USubsonicEventSubscriberBase : public UAudioMixerEngineSubsystem, public Core::ISubsonicEventSubscriberInterface
	{
		GENERATED_BODY()

	public:
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;
	};
} // namespace UE::Subsonic
#undef UE_API // SUBSONICENGINE_API
