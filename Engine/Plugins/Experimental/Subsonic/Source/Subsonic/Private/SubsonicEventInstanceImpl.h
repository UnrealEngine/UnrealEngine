// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"

class UAudioComponent;
class USoundBase;

class FSubsonicEventInstanceImpl
{
public:
	FSubsonicEventInstanceImpl();

	void PlaySound(const UObject* WorldContextObject, USoundBase* Sound);

	void Stop();

private:
	TArray<TWeakObjectPtr<UAudioComponent>> AudioComponents;
};
