// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RefCounted.h"

#include "PassthroughObject.h"

class USkeletalMesh;


namespace UE::Mutable::Private
{
	class FMesh;

	class FLOD : public FResource
	{
	public:
		// FResource interface
		virtual int32 GetDataSize() const override { return 0; }
		
		TArray<TManagedPtr<const FMesh>> Meshes;
	};
}

