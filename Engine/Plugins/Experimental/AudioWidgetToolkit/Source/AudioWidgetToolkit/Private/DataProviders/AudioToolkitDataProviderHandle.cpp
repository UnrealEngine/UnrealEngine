// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitDataProviderHandle.h"

#include "Interfaces/IAudioDataProviderHandle.h"
#include "Interfaces/IAudioSampleSource.h"

using namespace UE::Audio::WidgetToolkit;

void UAudioToolkitDataProviderHandle::SetProvider(const TSharedRef<IAudioDataProviderHandle>& InProvider)
{
	Provider = InProvider;
}

TSharedPtr<IAudioDataProviderHandle> UAudioToolkitDataProviderHandle::GetProvider() const
{
	return Provider;
}

bool UAudioToolkitDataProviderHandle::HasProvider() const
{
	return Provider.IsValid();
}

void UAudioToolkitDataProviderHandle::SetSource(const TSharedRef<IAudioSampleSource>& InSource)
{
	Source = InSource;
}

void UAudioToolkitDataProviderHandle::StartSource()
{
	if (Source.IsValid())
	{
		Source->Start();
	}
}

void UAudioToolkitDataProviderHandle::StopSource()
{
	if (Source.IsValid())
	{
		Source->Stop();
	}
}
