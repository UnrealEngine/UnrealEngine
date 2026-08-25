// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::Audio::WidgetToolkit
{
	// Base sink for a single data product of type T pushed from a provider.
	template <typename T>
	class IAudioDataReceiver
	{
	public:
		virtual ~IAudioDataReceiver() = default;

		// Receives a data product and applies it to the receiver.
		virtual void SetData(const T& InData) = 0;
	};
}
