// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Misc/Optional.h"
#include "UObject/GCObject.h"

template <typename T>
struct TUObjWrapper
{
	void Release()
	{
		if (Impl.IsSet())
		{
			Impl.GetValue().Object = nullptr;
		}
	}

	TUObjWrapper& operator=(T* InObject)
	{
		if (!Impl.IsSet())
		{
			Impl.Emplace();
		}
		Impl.GetValue().Object = InObject;
		return *this;
	}

	T& operator*() const
	{
		ULANG_ASSERTF(Impl.IsSet() && Impl.GetValue().Object, "Dereferencing null pointer");
		return *Impl.GetValue().Object;
	}
	T* operator->() const { return Impl.IsSet() ? Impl.GetValue().Object : nullptr; }
	operator T*() const { return Impl.IsSet() ? Impl.GetValue().Object : nullptr; }

	bool IsValid() const
	{
		return Impl.IsSet() && Impl.GetValue().Object != nullptr;
	}

private:
	struct FImpl : FGCObject
	{
		TObjectPtr<T> Object{nullptr};
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			if (Object)
			{
				Collector.AddReferencedObject(Object);
			}
		}
		virtual FString GetReferencerName() const override
		{
			return TEXT("TUObjWrapper");
		}
	};
	TOptional<FImpl> Impl;
};
