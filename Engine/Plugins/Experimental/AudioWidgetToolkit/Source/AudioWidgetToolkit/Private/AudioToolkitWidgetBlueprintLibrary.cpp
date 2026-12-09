// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioToolkitWidgetBlueprintLibrary.h"

#include "AudioWidgetToolkitLog.h"
#include "DataProviders/AudioToolkitDataProviderHandle.h"
#include "DataProviders/AudioToolkitSampleSources.h"
#include "DataProviders/AudioToolkitSamplesDataProvider.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Interfaces/IAudioDataProviderHandle.h"
#include "Interfaces/IAudioSampleSource.h"

using namespace UE::Audio::WidgetToolkit;

namespace UE::Audio::WidgetToolkit::AudioToolkitWidgetBlueprintLibraryPrivate
{
	UWorld* ResolveWorld(UObject* const InWorldContextObject)
	{
		if (GEngine == nullptr || InWorldContextObject == nullptr)
		{
			return nullptr;
		}

		return GEngine->GetWorldFromContextObject(InWorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
	}

	// A sample source paired with the provider consuming it. Both null when creation failed.
	struct FSampleSourceWiring
	{
		TSharedPtr<IAudioSampleSource> Source;
		TSharedPtr<FAudioToolkitSamplesDataProvider> Provider;
	};

	// Builds a source-provider pair tapping the given audio bus; both null if the world or bus is invalid.
	FSampleSourceWiring MakeAudioBusSampleWiring(UObject* const InWorldContextObject, TObjectPtr<UAudioBus> const InAudioBus, const float InTimeWindowMs)
	{
		TObjectPtr<UWorld> const World = ResolveWorld(InWorldContextObject);

		if (World == nullptr || InAudioBus == nullptr)
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "MakeAudioBusSampleWiring: null World or AudioBus; no wiring created.");

			return {};
		}

		const TSharedRef<FAudioToolkitBusSampleSource> Source = MakeShared<FAudioToolkitBusSampleSource>(World, InAudioBus);

		return { Source, MakeShared<FAudioToolkitSamplesDataProvider>(Source, InTimeWindowMs) };
	}

	// Builds a source-provider pair tapping the given submix; both null if the world or submix is invalid.
	FSampleSourceWiring MakeSubmixSampleWiring(UObject* const InWorldContextObject, TObjectPtr<USoundSubmix> const InSubmix, const float InTimeWindowMs)
	{
		TObjectPtr<UWorld> const World = ResolveWorld(InWorldContextObject);

		if (World == nullptr || InSubmix == nullptr)
		{
			UE_LOGF(LogAudioWidgetToolkit, Warning, "MakeSubmixSampleWiring: null World or Submix; no wiring created.");

			return {};
		}

		const TSharedRef<FAudioToolkitSubmixSampleSource> Source = MakeShared<FAudioToolkitSubmixSampleSource>(World, InSubmix);

		return { Source, MakeShared<FAudioToolkitSamplesDataProvider>(Source, InTimeWindowMs) };
	}

	// Resolves the receiver interface from a script-interface argument. Prefers the cached interface pointer, but
	// falls back to the object's class interface map: Blueprint frequently leaves the cached pointer null (e.g.
	// for elements of a TArray<TScriptInterface<>>) while the object pointer is set.
	IAudioToolkitUMGWidgetDataReceiver* ResolveReceiver(const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget)
	{
		IAudioToolkitUMGWidgetDataReceiver* Receiver = InReceiverWidget.GetInterface();

		if (Receiver == nullptr)
		{
			Receiver = Cast<IAudioToolkitUMGWidgetDataReceiver>(InReceiverWidget.GetObject());
		}

		return Receiver;
	}

	// Attaches a receiver widget to the given provider. No-op if the widget does not implement the receiver interface.
	void AttachWidget(const TSharedRef<IAudioDataProviderHandle>& InProvider, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget)
	{
		IAudioToolkitUMGWidgetDataReceiver* const Receiver = ResolveReceiver(InReceiverWidget);

		if (Receiver)
		{
			Receiver->AttachToProvider(InProvider);
		}
	}

	// Starts capture on the wiring and attaches the receiver widget. No-op when the wiring failed to build.
	void StartWiringAndAttach(const FSampleSourceWiring& InWiring, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget)
	{
		if (InWiring.Provider.IsValid())
		{
			// Fire-and-forget path: capture starts immediately and runs for the wiring's lifetime.
			InWiring.Source->Start();
			AttachWidget(InWiring.Provider.ToSharedRef(), InReceiverWidget);
		}
	}

	// Wraps the wiring in a Blueprint-facing handle. Returns null when the wiring failed to build.
	UAudioToolkitDataProviderHandle* MakeHandleFromWiring(const FSampleSourceWiring& InWiring)
	{
		if (!InWiring.Provider.IsValid())
		{
			return nullptr;
		}

		TObjectPtr<UAudioToolkitDataProviderHandle> const Handle = NewObject<UAudioToolkitDataProviderHandle>();
		Handle->SetProvider(InWiring.Provider.ToSharedRef());
		Handle->SetSource(InWiring.Source.ToSharedRef());

		return Handle;
	}
}

void UAudioToolkitWidgetBlueprintLibrary::StartAudioBusVisualization(UObject* const InWorldContextObject, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget, UAudioBus* const InAudioBus, const float InTimeWindowMs)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	// Validate the receiver before any wiring exists: a discarded wiring's teardown stops the bus globally.
	if (ResolveReceiver(InReceiverWidget) == nullptr)
	{
		UE_LOGF(LogAudioWidgetToolkit, Warning, "StartAudioBusVisualization: receiver widget is null or not a data receiver; visualization not started.");

		return;
	}

	StartWiringAndAttach(MakeAudioBusSampleWiring(InWorldContextObject, InAudioBus, InTimeWindowMs), InReceiverWidget);
}

void UAudioToolkitWidgetBlueprintLibrary::StartSubmixVisualization(UObject* const InWorldContextObject, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget, USoundSubmix* const InSubmix, const float InTimeWindowMs)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	// Validate the receiver before any wiring exists: a discarded wiring's teardown stops the submix capture.
	if (ResolveReceiver(InReceiverWidget) == nullptr)
	{
		UE_LOGF(LogAudioWidgetToolkit, Warning, "StartSubmixVisualization: receiver widget is null or not a data receiver; visualization not started.");

		return;
	}

	StartWiringAndAttach(MakeSubmixSampleWiring(InWorldContextObject, InSubmix, InTimeWindowMs), InReceiverWidget);
}

UAudioToolkitDataProviderHandle* UAudioToolkitWidgetBlueprintLibrary::CreateAudioBusSampleDataProvider(UObject* const InWorldContextObject, UAudioBus* const InAudioBus, const float InTimeWindowMs)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	return MakeHandleFromWiring(MakeAudioBusSampleWiring(InWorldContextObject, InAudioBus, InTimeWindowMs));
}

UAudioToolkitDataProviderHandle* UAudioToolkitWidgetBlueprintLibrary::CreateSubmixSampleDataProvider(UObject* const InWorldContextObject, USoundSubmix* const InSubmix, const float InTimeWindowMs)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	return MakeHandleFromWiring(MakeSubmixSampleWiring(InWorldContextObject, InSubmix, InTimeWindowMs));
}

void UAudioToolkitWidgetBlueprintLibrary::AddWidgetToDataProvider(UAudioToolkitDataProviderHandle* const InHandle, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	if (InHandle == nullptr || !InHandle->HasProvider())
	{
		return;
	}

	AttachWidget(InHandle->GetProvider().ToSharedRef(), InReceiverWidget);
}

void UAudioToolkitWidgetBlueprintLibrary::AddWidgetsToDataProvider(UAudioToolkitDataProviderHandle* const InHandle, const TArray<TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>>& InReceiverWidgets)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	if (InHandle == nullptr || !InHandle->HasProvider())
	{
		return;
	}

	const TSharedRef<IAudioDataProviderHandle> Provider = InHandle->GetProvider().ToSharedRef();

	for (const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& ReceiverWidget : InReceiverWidgets)
	{
		AttachWidget(Provider, ReceiverWidget);
	}
}

void UAudioToolkitWidgetBlueprintLibrary::RemoveWidgetFromDataProvider(const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget)
{
	using namespace AudioToolkitWidgetBlueprintLibraryPrivate;

	IAudioToolkitUMGWidgetDataReceiver* const Receiver = ResolveReceiver(InReceiverWidget);

	if (Receiver)
	{
		Receiver->DetachProvider();
	}
}
