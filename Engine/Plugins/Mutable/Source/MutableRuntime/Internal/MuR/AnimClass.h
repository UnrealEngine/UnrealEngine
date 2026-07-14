// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"

class UClass;


namespace UE::Mutable::Private
{
	class FAnimClass : public FResource
	{
	public:
		virtual int32 GetDataSize() const override;

		TManagedPtr<FAnimClass> Clone() const;

		TPassthroughObjectPtr<UClass> PassthroughObject;
		
		TMap<FName, TManagedPtr<const FAnimClass>> LinkedAnimClass;
	};
}
