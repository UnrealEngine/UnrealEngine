// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"
#include "MTFNativeTestIndex.h"

// Each MTF_ macro is the engine macro plus an FNativeTestIndex entry; MTF_BEGIN_DEFINE_SPEC registers nothing, MTF_END_DEFINE_SPEC does.

#if WITH_AUTOMATION_WORKER
	#define MTF_REGISTER_AUTOMATION_TEST_INSTANCE(Instance) \
		namespace \
		{ \
			::UE::MTF::FNativeTestRegistration UE_JOIN(Instance, MTFRegistration)(Instance, TEXT(UE_MODULE_NAME)); \
		}
#else
	#define MTF_REGISTER_AUTOMATION_TEST_INSTANCE(Instance)
#endif

#define MTF_IMPLEMENT_SIMPLE_AUTOMATION_TEST(TClass, PrettyName, TFlags, ...) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(TClass, PrettyName, TFlags __VA_OPT__(,) __VA_ARGS__) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationTestInstance)

#define MTF_IMPLEMENT_COMPLEX_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationTestInstance)

#define MTF_IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(TClass, TBaseClass, PrettyName, TFlags, ...) \
	IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(TClass, TBaseClass, PrettyName, TFlags __VA_OPT__(,) __VA_ARGS__) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationTestInstance)

#define MTF_IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(TClass, TBaseClass, PrettyName, TFlags) \
	IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(TClass, TBaseClass, PrettyName, TFlags) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationTestInstance)

#define MTF_DEFINE_SPEC(TClass, PrettyName, TFlags) \
	DEFINE_SPEC(TClass, PrettyName, TFlags) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationSpecInstance)

#define MTF_BEGIN_DEFINE_SPEC(TClass, PrettyName, TFlags, ...) \
	BEGIN_DEFINE_SPEC(TClass, PrettyName, TFlags __VA_OPT__(,) __VA_ARGS__)

#define MTF_END_DEFINE_SPEC(TClass) \
	END_DEFINE_SPEC(TClass) \
	MTF_REGISTER_AUTOMATION_TEST_INSTANCE(TClass##AutomationSpecInstance)
