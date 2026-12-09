// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntitySkeletalAnimation.h"
#include "EntityTestSuite.test_skeletal_mesh_component.gen.h"
#include "EntityTestSuite.test_skeletal_animation.gen.h"
#include "EntityTestSuite.test_skeletal_animation_looping.gen.h"
#include "EntityTestSuite.test_uaf_system_animation.gen.h"
#include "EntityTestSuite.skeletal_animation_test_event_sink.gen.h"
#include "MeshEntityComponent.h"

namespace verse
{

class test_skeletal_mesh_component : public mesh_component
{
	TEST_SKELETAL_MESH_COMPONENT_DEF();
};

class test_skeletal_animation : public skeletal_animation
{
	TEST_SKELETAL_ANIMATION_DEF();

public:
	TInterfaceInstance<verse::cancelable> Cancelable{EDefaultConstructNonNullPtr::Uninitialized};
	
	// Verse fields
	TVal<bool> IsLooping;
};

class test_skeletal_animation_looping : public test_skeletal_animation
{
	TEST_SKELETAL_ANIMATION_LOOPING_DEF();
};

class test_uaf_system_animation : public skeletal_animation
{
	TEST_UAF_SYSTEM_ANIMATION_DEF();

public:
	TInterfaceInstance<verse::cancelable> Cancelable{EDefaultConstructNonNullPtr::Uninitialized};
};

// Test-only sink (see SkeletalAnimationTests.native.verse). OnSignal is bound to a listenable via the
// SubscribeTo native-callable; each invocation bumps the C++ counter so tests can assert event firing.
class skeletal_animation_test_event_sink : public UObject
{
	SKELETAL_ANIMATION_TEST_EVENT_SINK_BODY();

public:
	int32 Cpp_SignalCount = 0;

	// Verse API
	void OnSignal() { ++Cpp_SignalCount; }
};

}

