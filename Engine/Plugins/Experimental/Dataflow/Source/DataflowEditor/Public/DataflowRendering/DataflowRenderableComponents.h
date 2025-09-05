// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/UnrealNames.h"

class AActor;
class UPrimitiveComponent;

namespace UE::Dataflow
{
	/**
	* List of renderable components for a sepcific root actor
	* this class is used by IRenderableType to collect the components to render 
	*/
	struct FRenderableComponents
	{
	public:
		FRenderableComponents(AActor* InRootActor)
			: RootActor(InRootActor)
		{}

		/**
		* Create a new component of a specific type ( needs to inherit from UPrimitiveComponent )
		* and add it to the list 
		* returns  the newly added component so that it can be configured by the caller 
		*/
		template<typename T UE_REQUIRES(TIsDerivedFrom<T, UPrimitiveComponent>::Value)>
		T* AddNewComponent(FName ComponentName = NAME_None, UObject* ComponentParent = nullptr)
		{
			// Todo: Will need to fix the name clashing
			//const FName ObjectName = MakeUniqueObjectName(ObjectOwner, T::StaticClass(), FName(ComponentName));
			
			// for now always allocate a new one - in the future we could use a pool 
			T* NewComponent = ComponentParent ? NewObject<T>(ComponentParent) : NewObject<T>(RootActor);
			if (NewComponent)
			{
				Components.Add(NewComponent);
			}
			return NewComponent;
		}

		const TArray<UPrimitiveComponent*>& GetComponents() const { return Components; }

	private:
		AActor* RootActor = nullptr;
		TArray<UPrimitiveComponent*> Components;
	};
}
