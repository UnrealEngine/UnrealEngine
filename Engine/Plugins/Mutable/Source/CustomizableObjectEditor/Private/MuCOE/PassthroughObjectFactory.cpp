// Copyright Epic Games, Inc. All Rights Reserved.

#include "PassthroughObjectFactory.h"


namespace UE::Mutable::Private
{
	PASSTHROUGH_ID FPassthroughObjectFactory::Add(UObject& Object)
	{
		TSoftObjectPtr<UObject> SoftObjectPtr(&Object);
		
		PASSTHROUGH_ID Id = GetPassthroughId(SoftObjectPtr);
		while (TSoftObjectPtr<UObject>* PassthroughObject = PassthroughObjects.Find(Id))
		{
			if (*PassthroughObject == &Object)
			{
				return Id;
			}
			else
			{
				++Id;
			}
		}
	
		PassthroughObjects.Add(Id, SoftObjectPtr);

		return Id;
	}


	TMap<PASSTHROUGH_ID, TSoftObjectPtr<UObject>>& FPassthroughObjectFactory::GetAll()
	{
		return PassthroughObjects;
	}
}
