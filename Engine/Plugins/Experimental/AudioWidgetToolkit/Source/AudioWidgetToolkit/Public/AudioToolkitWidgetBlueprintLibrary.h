// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Interfaces/IAudioToolkitUMGWidgetDataReceiver.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ScriptInterface.h"

#include "AudioToolkitWidgetBlueprintLibrary.generated.h"

#define UE_API AUDIOWIDGETTOOLKIT_API

class UAudioBus;
class UAudioToolkitDataProviderHandle;
class USoundSubmix;

UCLASS(MinimalAPI)
class UAudioToolkitWidgetBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Taps the given audio bus and feeds it to any widget that receives sample-data views.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit", meta = (WorldContext = "InWorldContextObject"))
	static UE_API void StartAudioBusVisualization(UObject* const InWorldContextObject, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget, UAudioBus* const InAudioBus, const float InTimeWindowMs = 50.0f);

	// Taps the given submix and feeds it to any widget that receives sample-data views.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit", meta = (WorldContext = "InWorldContextObject"))
	static UE_API void StartSubmixVisualization(UObject* const InWorldContextObject, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget, USoundSubmix* const InSubmix, const float InTimeWindowMs = 50.0f);

	// Creates a data provider that taps the given audio bus. Attach widgets with AddWidgetToDataProvider and call StartSource on the handle to begin capture. Keep the returned handle referenced (e.g. in a Blueprint variable): it is the capture start/stop control, and dropping it forfeits that control without stopping capture. Returns null if the bus or world context is invalid.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit", meta = (WorldContext = "InWorldContextObject"))
	static UE_API UAudioToolkitDataProviderHandle* CreateAudioBusSampleDataProvider(UObject* const InWorldContextObject, UAudioBus* const InAudioBus, const float InTimeWindowMs = 50.0f);

	// Creates a data provider that taps the given submix. Attach widgets with AddWidgetToDataProvider and call StartSource on the handle to begin capture. Keep the returned handle referenced: it is the capture start/stop control, and dropping it forfeits that control without stopping capture. Returns null if the submix or world context is invalid.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit", meta = (WorldContext = "InWorldContextObject"))
	static UE_API UAudioToolkitDataProviderHandle* CreateSubmixSampleDataProvider(UObject* const InWorldContextObject, USoundSubmix* const InSubmix, const float InTimeWindowMs = 50.0f);

	// Attaches a single widget to the provider so it is driven by the same windows as any other attached widget.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit")
	static UE_API void AddWidgetToDataProvider(UAudioToolkitDataProviderHandle* const InHandle, const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget);

	// Attaches several widgets to the same provider in one call.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit")
	static UE_API void AddWidgetsToDataProvider(UAudioToolkitDataProviderHandle* const InHandle, const TArray<TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>>& InReceiverWidgets);

	// Detaches a widget from whichever provider is driving it. The provider keeps running for any widgets that remain attached.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit")
	static UE_API void RemoveWidgetFromDataProvider(const TScriptInterface<IAudioToolkitUMGWidgetDataReceiver>& InReceiverWidget);
};

#undef UE_API
