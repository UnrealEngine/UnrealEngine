// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_result.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_component.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_predicts_component.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_sphere_part.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_sphere_mesh_component.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_cube_part.gen.h"
#include "EntityTestSuite.TestPhysicsHook.test_physics_cube_mesh_component.gen.h"

namespace verse
{
	class test_physics_result : public UObject
	{
		TEST_PHYSICS_RESULT_BODY();

	public:
		// Verse API
		verse::TPtr<bool> Success;
		verse::TPtr<verse::string> What;
	};

	class test_physics_component : public component
	{
		TEST_PHYSICS_COMPONENT_BODY();
	};

	class test_physics_predicts_component : public component
	{
		TEST_PHYSICS_PREDICTS_COMPONENT_BODY();

	public:

		int Cpp_Marker = 0;

		// Verse API
		void InvokedPredictsFunc()
		{
			++Cpp_Marker;
		}
		TVal<TInterfaceInstance<verse::listenable>> PredictsEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};


	class test_physics_sphere_part : public mesh_part
	{
		TEST_PHYSICS_SPHERE_PART_BODY();
	};
	class test_physics_sphere_mesh_component : public mesh_component
	{
		TEST_PHYSICS_SPHERE_MESH_COMPONENT_BODY();

	public:
		// Verse API
		TVal<TNonNullPtr<verse::test_physics_sphere_part>> Body{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	class test_physics_cube_part : public mesh_part
	{
		TEST_PHYSICS_CUBE_PART_BODY();
	};
	class test_physics_cube_mesh_component : public mesh_component
	{
		TEST_PHYSICS_CUBE_MESH_COMPONENT_BODY();

	public:
		// Verse API
		TVal<TNonNullPtr<verse::test_physics_cube_part>> Body{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}
