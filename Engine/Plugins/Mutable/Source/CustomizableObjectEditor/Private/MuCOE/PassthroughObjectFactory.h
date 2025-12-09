// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "MuR/PassthroughObject.h"


namespace UE::Mutable::Private
{
	class FPassthroughObjectFactory
	{
	public:
		PASSTHROUGH_ID Add(UObject& Object);
		
		TMap<PASSTHROUGH_ID, TSoftObjectPtr<UObject>>& GetAll();
		
	private:
		TMap<PASSTHROUGH_ID, TSoftObjectPtr<UObject>> PassthroughObjects;
	};	
}
