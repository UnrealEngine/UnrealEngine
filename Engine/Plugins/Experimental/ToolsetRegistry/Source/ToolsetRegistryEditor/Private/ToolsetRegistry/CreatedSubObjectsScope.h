// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/Object.h"
#include "UObject/UObjectHash.h"

namespace UE::ToolsetRegistry::Internal
{

/**
 * Marks as garbage, when it ends, the sub-objects created under Outer since it began, unless Keep was called.
 * The JSON converter outers every sub-object it creates to the object it converts for. A null or destroyed Outer tracks nothing.
 */
class FCreatedSubObjectsScope
{
public:
	explicit FCreatedSubObjectsScope(UObject* InOuter)
		: Outer(InOuter)
	{
		if (IsValid(Outer))
		{
			ForEachObjectWithOuter(Outer, [this](UObject* SubObject) { SubObjectsBefore.Add(SubObject); }, EGetObjectsFlags::None);
		}
	}

	~FCreatedSubObjectsScope()
	{
		End();
	}

	UE_NONCOPYABLE(FCreatedSubObjectsScope)

	/** Ends the scope now, so a sub-object created under Outer after this call is left alone. */
	void End()
	{
		if (IsValid(Outer) && !bKeepsSubObjects)
		{
			ForEachObjectWithOuter(Outer, [this](UObject* SubObject)
			{
				if (!SubObjectsBefore.Contains(SubObject))
				{
					SubObject->MarkAsGarbage();
				}
			}, EGetObjectsFlags::None);
		}
		Outer = nullptr;
	}

	void Keep()
	{
		bKeepsSubObjects = true;
	}

private:
	UObject* Outer;
	TSet<UObject*> SubObjectsBefore;
	bool bKeepsSubObjects = false;
};

}  // namespace UE::ToolsetRegistry::Internal
