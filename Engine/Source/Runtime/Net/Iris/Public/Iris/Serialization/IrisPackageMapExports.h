// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

class UObject;

namespace UE::Net
{
	// In order to properly capture exported data when calling in to old style NetSerialize methods
	// we need to capture and inject certain types.
	struct FIrisPackageMapExports
	{
		typedef TArray<TObjectPtr<UObject>, TInlineAllocator<4>> FObjectReferenceArray;
		typedef TArray<FName, TInlineAllocator<4>> FNameArray;

		bool IsEmpty() const
		{
			return References.IsEmpty() && Names.IsEmpty();
		}

		void Reset()
		{
			References.Reset();
			Names.Reset();
		}

		FObjectReferenceArray References;
		FNameArray Names;
	};
}
