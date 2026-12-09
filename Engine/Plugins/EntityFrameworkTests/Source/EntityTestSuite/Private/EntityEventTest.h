// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"

#include "EntityTestSuite.test_contentscope_events_component.gen.h"
#include "EntityTestSuite.test_contentscope_execution_component.gen.h"

namespace verse
{
	class test_contentscope_events_component : public component
	{
		TEST_CONTENTSCOPE_EVENTS_COMPONENT_DEF()

	public:
		verse::TPtr<TOptional<TInterfaceInstance<verse::cancelable>>> KeyframedEvent;
		TVal<TInterfaceInstance<verse::listenable>> KeyframeReachedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	class test_contentscope_execution_component : public component
	{
		TEST_CONTENTSCOPE_EXECUTION_COMPONENT_DEF()

	public:
		verse::TPtr<TOptional<TInterfaceInstance<verse::cancelable>>> PrePhysEvent;
	};
}