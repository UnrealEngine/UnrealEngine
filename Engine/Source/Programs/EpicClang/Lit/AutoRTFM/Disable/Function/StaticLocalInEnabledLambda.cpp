// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s

// A disabled struct's constructor called from a static local initializer inside
// an enabled lambda should NOT produce a validation error. The static init is
// hoisted to an open function by HoistStaticLocalInitializerBlocks().

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

struct AUTORTFM_DISABLE MyStruct
{
	MyStruct() { DisabledFunction(); }
};

extern "C" void Test()
{
	auto Lambda = [] AUTORTFM_ENABLE
	{
		static MyStruct Mine;
	};
	Lambda();
}
