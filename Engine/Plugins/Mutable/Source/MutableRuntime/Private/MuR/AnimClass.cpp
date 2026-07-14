// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/AnimClass.h"


namespace UE::Mutable::Private
{
	int32 FAnimClass::GetDataSize() const
	{
		return LinkedAnimClass.GetAllocatedSize();
	}


	TManagedPtr<FAnimClass> FAnimClass::Clone() const
	{
		TManagedPtr<FAnimClass> New = MakeManaged<FAnimClass>();

		New->PassthroughObject = PassthroughObject;
		New->LinkedAnimClass = LinkedAnimClass;

		return New;
	}
}
