// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"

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

public:
	void AddListener(BaseNotifyOnChanged* Listener)
	{
		if (Listener)
		{
			Listeners.Add(Listener);
		}
	}

	void RemoveListener(BaseNotifyOnChanged* Listener)
	{
		Listeners.Remove(Listener);
	}

	void PreChange(const TType* Changed, TChangeInfo Info)
	{
		// Iterate over a copy so listeners can add/remove listeners during the callback.
		for (BaseNotifyOnChanged* Listener : Listeners.Array())
		{
			Listener->PreChange(Changed, Info);
		}
	}

	void PostChange(const TType* Changed, TChangeInfo Info)
	{
		// Iterate over a copy so listeners can add/remove listeners during the callback.
		for (BaseNotifyOnChanged* Listener : Listeners.Array())
		{
			Listener->PostChange(Changed, Info);
		}
	}
	
	const TSet<BaseNotifyOnChanged*>& GetListeners() const
	{
		return Listeners;
	}
};
