// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Single chokepoint for including the protobuf compiler headers. Wraps them in
// THIRD_PARTY_INCLUDES_START/END and pushes/undefs the Windows API macros that
// collide with protobuf identifiers (GetObject, SendMessage, GetMessage, etc.).
// Every translation unit that touches protobuf types includes THIS header instead
// of the protobuf headers directly.

#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START

// Windows.h (pulled in transitively by Core) defines a swarm of function-like macros
// that clobber method names used inside protobuf's descriptor/compiler API. Stash and
// undefine them for the duration of the protobuf includes, then restore via pop_macro.
#if PLATFORM_WINDOWS
	#pragma push_macro("GetObject")
	#pragma push_macro("GetMessage")
	#pragma push_macro("SendMessage")
	#pragma push_macro("GetClassName")
	#pragma push_macro("TYPE_BOOL")
	#pragma push_macro("OPTIONAL")
	#undef GetObject
	#undef GetMessage
	#undef SendMessage
	#undef GetClassName
	#undef TYPE_BOOL
	#undef OPTIONAL
#endif

// protobuf occasionally collides with the UE 'check' / 'verify' macros too.
#pragma push_macro("check")
#pragma push_macro("verify")
#undef check
#undef verify

#include <google/protobuf/compiler/plugin.h>
#include <google/protobuf/compiler/plugin.pb.h>
#include <google/protobuf/compiler/code_generator.h>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/descriptor.pb.h>
#include <google/protobuf/io/zero_copy_stream.h>

#pragma pop_macro("verify")
#pragma pop_macro("check")

#if PLATFORM_WINDOWS
	#pragma pop_macro("OPTIONAL")
	#pragma pop_macro("TYPE_BOOL")
	#pragma pop_macro("GetClassName")
	#pragma pop_macro("SendMessage")
	#pragma pop_macro("GetMessage")
	#pragma pop_macro("GetObject")
#endif

THIRD_PARTY_INCLUDES_END
