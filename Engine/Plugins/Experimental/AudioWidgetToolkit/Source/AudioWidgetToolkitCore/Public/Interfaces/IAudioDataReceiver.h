// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
