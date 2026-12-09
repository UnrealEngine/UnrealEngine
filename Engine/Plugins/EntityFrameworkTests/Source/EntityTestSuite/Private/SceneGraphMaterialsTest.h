// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Component.h"
#include "EntityTestSuite.test_material_component.gen.h"
#include "EntityTestSuite.test_material.gen.h"
#include "EntityTestSuite.test_different_material_component.gen.h"
#include "EntityTestSuite.test_grouped_material.gen.h"
#include "EntityTestSuite.test_grouped_material_component.gen.h"
#include "EntityTestSuite.test_preserve_color_alpha_material.gen.h"

namespace verse
{
	
//------------------------------------------------------------------------
class test_material : public material
{
	TEST_MATERIAL_BODY();

	void OnRep_BaseColor();
};

//------------------------------------------------------------------------
class test_material_component : public component
{
	TEST_MATERIAL_COMPONENT_BODY();

public:

	void ChangeDynamicMaterial(test_material* NewMaterial);

	test_material* GetDynamicMaterial() const
	{
		return DynamicMaterial.Get().IsSet() ? DynamicMaterial.Get().GetValue().Get() : nullptr;
	}

	TPtr<TOptional<TNonNullPtr<test_material>>> DynamicMaterial;
	TVal<TNonNullPtr<test_material>> SubobjectMaterial{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<material>> EditableMaterial{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

protected:

	virtual void OnBeginSimulation() override;
	virtual void OnEndSimulation() override;
};

//------------------------------------------------------------------------
class test_different_material_component : public component
{
	TEST_DIFFERENT_MATERIAL_COMPONENT_BODY();

public:

	void ChangeDynamicMaterial(test_material* NewMaterial);

	test_material* GetDynamicMaterial() const
	{
		return DynamicMaterial.Get().IsSet() ? DynamicMaterial.Get().GetValue().Get() : nullptr;
	}

	TPtr<TOptional<TNonNullPtr<test_material>>> DynamicMaterial;

};

//------------------------------------------------------------------------
class test_grouped_material : public material
{
	TEST_GROUPED_MATERIAL_BODY();

public:

	virtual void OnRep_GroupedVerseAssetProperty(const FGroupedRepNotifyInfo& Info) override;

	/** Properties received by OnRep_GroupedVerseAssetProperty, in call order. */
	TArray<FName> GroupedRepNotifyProperties;
};

//------------------------------------------------------------------------
class test_preserve_color_alpha_material : public material
{
	TEST_PRESERVE_COLOR_ALPHA_MATERIAL_BODY();
};

//------------------------------------------------------------------------
class test_grouped_material_component : public component
{
	TEST_GROUPED_MATERIAL_COMPONENT_BODY();

public:

	test_grouped_material* GetDynamicMaterial() const
	{
		return DynamicMaterial.Get().IsSet() ? DynamicMaterial.Get().GetValue().Get() : nullptr;
	}

	TPtr<TOptional<TNonNullPtr<test_grouped_material>>> DynamicMaterial;

protected:

	virtual void OnBeginSimulation() override;
	virtual void OnEndSimulation() override;
};


} // namespace verse

