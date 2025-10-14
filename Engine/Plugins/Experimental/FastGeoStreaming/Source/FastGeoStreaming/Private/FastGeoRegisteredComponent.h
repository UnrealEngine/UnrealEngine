// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoComponent.h"
#include "FastGeoContainer.h"
#include "FastGeoWeakElement.h"

struct FFastGeoRegisteredComponent
{
	FFastGeoRegisteredComponent(FFastGeoComponent* InComponent)
		: Component(InComponent)
	{
		check(InComponent);
		check(InComponent->GetOwnerContainer());
		RegistrationEpoch = InComponent->GetOwnerContainer()->RegistrationEpoch;
	}

	template <class T>
	FORCEINLINE T* TryGetRegistered() const
	{
		if (T* ComponentPtr = Component.Get<T>())
		{
			if (ComponentPtr->GetOwnerContainer()->IsRegistered() &&
				RegistrationEpoch == ComponentPtr->GetOwnerContainer()->RegistrationEpoch)
			{
				return ComponentPtr;
			}
		}
		return nullptr;
	}

	FORCEINLINE bool operator==(const FFastGeoRegisteredComponent& Other) const
	{
		return Component == Other.Component && RegistrationEpoch == Other.RegistrationEpoch;
	}

private:
	FWeakFastGeoComponent Component;
	int32 RegistrationEpoch = -1;
};