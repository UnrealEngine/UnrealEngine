// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DetailRowMenuContext.h"

#include "IDetailsView.h"
#include "PropertyHandle.h"

TArray<FName> UDetailRowMenuContext::GetPropertyNames() const
{
	TArray<FName> Names;
	Names.Reserve(PropertyHandles.Num());

	for (const TSharedPtr<IPropertyHandle>& Handle : PropertyHandles)
	{
		if (Handle.IsValid() && Handle->IsValidHandle())
		{
			if (const FProperty* Property = Handle->GetProperty())
			{
				Names.Add(Property->GetFName());
			}
		}
	}

	return Names;
}

TArray<UObject*> UDetailRowMenuContext::GetSelectedObjects() const
{
	TArray<UObject*> Result;

	if (TSharedPtr<IDetailsView> PinnedDetailsView = DetailsView.Pin())
	{
		const TArray<TWeakObjectPtr<UObject>>& WeakObjects = PinnedDetailsView->GetSelectedObjects();
		Result.Reserve(WeakObjects.Num());

		for (const TWeakObjectPtr<UObject>& WeakObject : WeakObjects)
		{
			if (UObject* Object = WeakObject.Get())
			{
				Result.Add(Object);
			}
		}
	}

	return Result;
}
