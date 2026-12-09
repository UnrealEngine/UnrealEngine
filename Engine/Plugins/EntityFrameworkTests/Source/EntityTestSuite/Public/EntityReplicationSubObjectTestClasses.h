// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "EntityTestSuite.test_subobject_value.gen.h"
#include "EntityTestSuite.test_subobject_value_derived.gen.h"
#include "EntityTestSuite.test_subobject_base_component.gen.h"
#include "EntityTestSuite.test_subobject_base_component_derived.gen.h"
#include "EntityTestSuite.test_subobject_override_component.gen.h"
#include "EntityTestSuite.test_subobject_infunction_component.gen.h"

namespace verse
{

//------------------------------------------------------------------------
class test_subobject_value : public UObject
{
	TEST_SUBOBJECT_VALUE_DEF();

public:

	virtual bool IsSupportedForNetworking() const override
	{
		return true;
	}

	void OnRep_VarInt()
	{
		OnRep_VarIntCount++;
	}

	void SetVarInt(int64 InValue) { VarInt.Set(InValue, this); }

	verse::TPtr<int64> VarInt;

	uint32 OnRep_VarIntCount = 0;
};

//------------------------------------------------------------------------
class test_subobject_value_derived : public test_subobject_value
{
	TEST_SUBOBJECT_VALUE_DERIVED_DEF();
};

//------------------------------------------------------------------------
class test_subobject_base_component : public component
{
	TEST_SUBOBJECT_BASE_COMPONENT_DEF();

public:

	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;

	ENTITYTESTSUITE_API test_subobject_value* SetSubObject();
	test_subobject_value* GetSubObject() const
	{
		const TOptional<TNonNullPtr<test_subobject_value>>& SubObject = SubObjectInternal.Get();
		return SubObject.IsSet() ? SubObject.GetValue().Get() : nullptr;
	}
	ENTITYTESTSUITE_API void ResetSubObject();

	ENTITYTESTSUITE_API void SetSubObjectDirect(test_subobject_value* NewSubObject);

	void AssignSubObject(TNonNullPtr<test_subobject_value> NewValue) { SetSubObjectDirect(NewValue.Get()); }

	verse::TPtr<TOptional<TNonNullPtr<test_subobject_value>>> SubObjectInternal;

protected:

	virtual test_subobject_value* CreateSubObject();

private:

	void RegisterSubObject(UObject* SubObject);
	void UnregisterSubObject(UObject* SubObject);
};

//------------------------------------------------------------------------
class test_subobject_base_component_derived : public test_subobject_base_component
{
	TEST_SUBOBJECT_BASE_COMPONENT_DERIVED_DEF();

protected:

	virtual test_subobject_value* CreateSubObject() override;
};

//------------------------------------------------------------------------
// Owner component that declares its subobject at the class level via a field-default override.
class test_subobject_override_component : public test_subobject_base_component
{
	TEST_SUBOBJECT_OVERRIDE_COMPONENT_DEF();
};

//------------------------------------------------------------------------
class test_subobject_infunction_component : public test_subobject_base_component
{
	TEST_SUBOBJECT_INFUNCTION_COMPONENT_DEF();
};

} // namespace verse
