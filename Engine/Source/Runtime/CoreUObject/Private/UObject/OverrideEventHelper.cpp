// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/OverrideEventHelper.h"
#include "UObject/OverridableManager.h"


namespace UE
{
	// helper class that constructs a change event using FPropertyVisitorPaths
	class ProxyChangeEvent : public FPropertyChangedChainEvent
	{
	public:
		ProxyChangeEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, EPropertyChangeType::Type ChangeType)
			: FPropertyChangedChainEvent(PropertyChain, CreateChangeEvent(Object, PropertyPath, ChangeType))
		{
			ArrayIndicesPerObject.AddDefaulted(ObjectIteratorIndex + 1);
			for (const FPropertyVisitorInfo& Info : PropertyPath.GetPath())
			{
				PropertyChain.AddTail(const_cast<FProperty*>(Info.Property));
				ArrayIndicesPerObject[ObjectIteratorIndex].Add(Info.Property->GetName(), Info.Index);
			}
			SetArrayIndexPerObject(ArrayIndicesPerObject);
		}

		ProxyChangeEvent(TNotNull<UObject*> Object, EPropertyChangeType::Type ChangeType)
			: FPropertyChangedChainEvent(PropertyChain, CreateChangeEvent(Object, {}, ChangeType))
		{}

		ProxyChangeEvent(TNotNull<UObject*> Object, const FPropertyChangedEvent& PropertyEvent, const FEditPropertyChain& InPropertyChain, EPropertyChangeType::Type ChangeType)
			: FPropertyChangedChainEvent(PropertyChain, const_cast<FPropertyChangedEvent&>(PropertyEvent))
		{
			FPropertyChangedChainEvent::ChangeType = ChangeType;
			// The copy constructor of PropertyChain was deleted so copy it manually here.
			for (FEditPropertyChain::TDoubleLinkedListNode* Itr = InPropertyChain.GetHead(); Itr && Itr->GetValue(); Itr = Itr->GetNextNode())
			{
				PropertyChain.AddTail(Itr->GetValue());
				if (InPropertyChain.GetActiveMemberNode() == Itr)
				{
					PropertyChain.SetActiveMemberPropertyNode(PropertyChain.GetTail()->GetValue());
				}
				if (InPropertyChain.GetActiveNode() == Itr)
				{
					PropertyChain.SetActivePropertyNode(PropertyChain.GetTail()->GetValue());
				}
			}
		}

	private:
		static FPropertyChangedEvent CreateChangeEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, EPropertyChangeType::Type ChangeType)
		{
			FProperty* ChangedProperty = PropertyPath.Num() > 0 ? const_cast<FProperty*>(PropertyPath.Top().Property) : nullptr;
			FPropertyChangedEvent Result(ChangedProperty, ChangeType, { Object });
			Result.ObjectIteratorIndex = 0;
			return Result;
		}

		TArray<TMap<FString, int32>> ArrayIndicesPerObject;

	public:
		FEditPropertyChain PropertyChain;
	};

	void SendOverrideObjectEvent(TNotNull<UObject*> Object)
	{
#if UE_EDITOR
		// an event with no provided property path will override the entire object
		ProxyChangeEvent ChangeEvent(Object, EPropertyChangeType::Unspecified);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendClearOverridesEvent(TNotNull<UObject*> Object)
	{
#if UE_EDITOR
		// a ResetToDefault event with no provided property path will clear all of the object's overrides
		ProxyChangeEvent ChangeEvent(Object, EPropertyChangeType::ResetToDefault);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendOverridePropertyEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, EPropertyChangeType::Type ChangeType)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyPath, ChangeType);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendOverridePropertyEvent(TNotNull<UObject*> Object, const FPropertyChangedEvent& PropertyEvent, const FEditPropertyChain& PropertyChain)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyEvent, PropertyChain, PropertyEvent.ChangeType);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendClearOverriddenPropertyEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyPath, EPropertyChangeType::ResetToDefault);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendClearOverriddenPropertyEvent(TNotNull<UObject*> Object, const FPropertyChangedEvent& PropertyEvent, const FEditPropertyChain& PropertyChain)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyEvent, PropertyChain, EPropertyChangeType::ResetToDefault);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendPreOverridePropertyEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyPath, EPropertyChangeType::Unspecified);
		FOverridableManager::Get().PreOverrideProperty(Object, ChangeEvent.PropertyChain);
#endif
	}

	void SendPreOverridePropertyEvent(TNotNull<UObject*> Object, const FEditPropertyChain& PropertyChain)
	{
#if UE_EDITOR
		FOverridableManager::Get().PreOverrideProperty(Object, PropertyChain);
#endif
	}

	void SendPostOverridePropertyEvent(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, const EPropertyChangeType::Type ChangeType)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyPath, ChangeType);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}

	void SendPostOverridePropertyEvent(TNotNull<UObject*> Object, const FPropertyChangedEvent& PropertyEvent, const FEditPropertyChain& PropertyChain)
	{
#if UE_EDITOR
		ProxyChangeEvent ChangeEvent(Object, PropertyEvent, PropertyChain, PropertyEvent.ChangeType);
		FOverridableManager::Get().PostOverrideProperty(Object, ChangeEvent);
		FPropertyBagRepository::Get().PostEditChangeChainProperty(Object, ChangeEvent);
#endif
	}
}
