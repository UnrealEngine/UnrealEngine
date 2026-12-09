// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyPathHelpers.h"

#include "PropertyPath.h"

namespace PropertyPathHelpers
{
	void BuildEditPropertyChain(const FPropertyPath& Path, FEditPropertyChain* OutPropertyChain)
	{
		for (int32 Index = 0, End = Path.GetNumProperties(); Index < End; ++Index)
		{
			const FPropertyInfo& PathNode = Path.GetPropertyInfo(Index);
			FProperty* Property = Path.GetPropertyInfo(Index).Property.Get();
			if ( Property )
			{
				// Skip over property window items that correspond to a single element in an array.
				// The FEditPropertyChain is lossy and cannot be used alone to traverse the property tree through containers
				if ( PathNode.ArrayIndex == INDEX_NONE && Property->GetOwnerProperty() == Property )
				{
					OutPropertyChain->AddTail( Property );
				}
			}
		}
	}

	FPropertyChangedEvent BuildPropertyChangedEvent(const FPropertyPath& Path, TMap<FPropertyChangeEventContainerKey, int32>* OutMap)
	{
		FPropertyChangedEvent Event(Path.GetLeafMostProperty().Property.Get());
		
		for (int32 Index = 0, End = Path.GetNumProperties(); Index < End; ++Index)
		{
			const FPropertyInfo& PathNode = Path.GetPropertyInfo(Index);
			if (PathNode.ArrayIndex != INDEX_NONE)
			{
				const FProperty* Property = Path.GetPropertyInfo(Index).Property.Get();
				if ( Property )
				{
					OutMap->Add(Property->GetName(), PathNode.ArrayIndex);
				}
			}
		}

		Event.SetArrayIndexPerObject(MakeArrayView(OutMap, 1));
		Event.ObjectIteratorIndex = 0;
		return Event;
	}

	TSharedRef<FPropertyPath> TrimPropertyPathRelativeTo(TSharedRef<FPropertyPath>& PropertyPath, UClass* Class)
	{
		// Find nearest UObject 
		const int32 PathLength = PropertyPath->GetNumProperties();
		int32 TrimAt = -1;
		bool bFoundUObject = false;
		for (int32 Index = PathLength - 1; Index >= 0; --Index)
		{
			// Walk from leafmost-up looking for the first property whose owner is a UClass
			const FPropertyInfo& PropertyInfo = PropertyPath->GetPropertyInfo(Index);

			const FProperty* Property = PropertyInfo.Property.Get();
			UClass* OwnerClass = Property ? Property->GetOwnerClass() : nullptr;
			if (OwnerClass && Class->IsChildOf(OwnerClass))
			{
				// Keep walking up until we find a property that is not owned
				// by the object's class
				bFoundUObject = true;
				continue;
			}

			if (bFoundUObject)
			{
				// Stop walking
				TrimAt = Index;
				break;
			}
		
		}
		TSharedRef<FPropertyPath> Trimmed = PropertyPath->TrimRoot(TrimAt + 1);
		return Trimmed;
	}
}
