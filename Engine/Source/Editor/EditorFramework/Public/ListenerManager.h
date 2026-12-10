// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeRWLock.h"

template<typename TType, typename TChangeInfo>
class INotifyOnChanged
{
public:
	virtual ~INotifyOnChanged() = default;

	virtual void PreChange(const TType* Changed, TChangeInfo ChangedType) = 0;
	virtual void PostChange(const TType* Changed, TChangeInfo ChangedType) = 0;
};

template<typename TType, typename TChangeInfo>
class FListenerManager
{
public:
	typedef INotifyOnChanged<TType, TChangeInfo> BaseNotifyOnChanged;

	template<typename TManagerType>
	class InnerListenerType : public BaseNotifyOnChanged
	{
	public:
		InnerListenerType()
		{
			TManagerType::Get().AddListener(this);
		}
		virtual ~InnerListenerType()
		{
			TManagerType::Get().RemoveListener(this);
		}
	};

private:
	TSet<BaseNotifyOnChanged*> Listeners;
	mutable FRWLock ListenersLock;

public:
	void AddListener(BaseNotifyOnChanged* Listener)
	{
		if (Listener)
		{
			UE::TWriteScopeLock<FRWLock> Lock(ListenersLock);
			Listeners.Add(Listener);
		}
	}

	void RemoveListener(BaseNotifyOnChanged* Listener)
	{
		UE::TWriteScopeLock<FRWLock> Lock(ListenersLock);
		Listeners.Remove(Listener);
	}

	void PreChange(const TType* Changed, TChangeInfo Info)
	{
		// Iterate over a copy so listeners can add/remove listeners during the callback.
		for (BaseNotifyOnChanged* Listener : GetListeners())
		{
			Listener->PreChange(Changed, Info);
		}
	}

	void PostChange(const TType* Changed, TChangeInfo Info)
	{
		// Iterate over a copy so listeners can add/remove listeners during the callback.
		for (BaseNotifyOnChanged* Listener : GetListeners())
		{
			Listener->PostChange(Changed, Info);
		}
	}
	
	TArray<BaseNotifyOnChanged*> GetListeners() const
	{
		UE::TReadScopeLock<FRWLock> Lock(ListenersLock);
		return Listeners.Array();
	}
};
