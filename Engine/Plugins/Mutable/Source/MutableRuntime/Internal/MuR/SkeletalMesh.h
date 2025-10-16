// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"

class USkeletalMesh;


namespace UE::Mutable::Private
{
	class FSkeletalMesh : public FResource
	{
	public:
		// FResource interface
		virtual int32 GetDataSize() const override { return 0; }
		
    	TPassthroughObjectPtr<USkeletalMesh> PassthroughObject;
	};
}

