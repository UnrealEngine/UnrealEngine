// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"

class UAudioComponent;
class USoundBase;


namespace UE::Subsonic
{
	class FSubsonicEventInstanceImpl
	{
	public:
		FSubsonicEventInstanceImpl();

		void PlaySound(const UObject* WorldContextObject, USoundBase* Sound);

		void Stop();

	private:
		TArray<TWeakObjectPtr<UAudioComponent>> AudioComponents;
	};
} // namespace UE::Subsonic
