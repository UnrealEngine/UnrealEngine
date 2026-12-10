// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVersePredictsModule.h"
#include "VerseField.h"
#include "VersePredictsTypes.h"

template <typename ObjectType>
class TVersePredictsVarRef;

template <typename ObjectType>
class TVersePredictsVarRef<TNonNullPtr<ObjectType>>
{
public:
	// TODO: at the moment this only supports referencing <predicts> vars of object type, but this
	//		 template can be expanded to support more kinds of values without breaking existing
	//		 uses.
	static_assert(std::is_convertible_v<ObjectType*, const UObjectBase*>);

	TVersePredictsVarRef(UObject* InOuter, verse::string&& InFieldName) {};
	~TVersePredictsVarRef() = default;
	
	TVersePredictsVarRef(const TVersePredictsVarRef&) = delete;
	TVersePredictsVarRef& operator=(const TVersePredictsVarRef&) = delete;
	TVersePredictsVarRef(TVersePredictsVarRef&&) = delete;
	TVersePredictsVarRef& operator=(TVersePredictsVarRef&&) = delete;

	ObjectType* Client_TryGetValue() const
	{
		return Get();
	}

	ObjectType* Server_GetValueChecked() const
	{
		return Get();
	}

	ObjectType* ServerOrClient_TryGetValue() const
	{
		return Get();
	}

private:
	ObjectType* Get() const
	{
		return Value.Get();
	}

	TVal<TNonNullPtr<ObjectType>> Value{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
};
