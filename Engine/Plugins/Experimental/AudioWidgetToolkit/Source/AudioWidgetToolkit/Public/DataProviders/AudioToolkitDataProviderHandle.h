// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

#include "AudioToolkitDataProviderHandle.generated.h"

namespace UE::Audio::WidgetToolkit
{
	class IAudioDataProviderHandle;
	class IAudioSampleSource;
}

/**
 * Blueprint-facing handle that keeps a shared data provider alive so that multiple receivers can be driven from the same source.
 * The handle is the capture start/stop control; attached widgets co-own the provider, so dropping the handle forfeits that control without stopping capture.
 * Product-agnostic - holds the provider through its non-templated base, so the same handle type serves every data product.
 */
UCLASS(MinimalAPI, BlueprintType)
class UAudioToolkitDataProviderHandle : public UObject
{
	GENERATED_BODY()

public:
	// Stores the provider this handle owns. Called by the factory that creates the handle.
	void SetProvider(const TSharedRef<UE::Audio::WidgetToolkit::IAudioDataProviderHandle>& InProvider);

	// Returns the owned provider, or null if none has been set.
	TSharedPtr<UE::Audio::WidgetToolkit::IAudioDataProviderHandle> GetProvider() const;

	// Returns true when a provider has been set.
	bool HasProvider() const;

	// Stores the sample source feeding the provider so its capture lifecycle can be driven through this handle.
	void SetSource(const TSharedRef<UE::Audio::WidgetToolkit::IAudioSampleSource>& InSource);

	// Begins capture on the owned sample source. Widgets attach independently; delivery starts once both source and provider run.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit")
	void StartSource();

	// Ends capture on the owned sample source.
	UFUNCTION(BlueprintCallable, Category = "Audio Widget Toolkit")
	void StopSource();

private:
	TSharedPtr<UE::Audio::WidgetToolkit::IAudioDataProviderHandle> Provider;
	TSharedPtr<UE::Audio::WidgetToolkit::IAudioSampleSource> Source;
};
