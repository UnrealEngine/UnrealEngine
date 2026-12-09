// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <emscripten.h>

// scratch pad for Wasm assertion macros macros.

#if DO_CHECK

// For the asm.js builds, use emscripten-specific versions of these macros

#define checkCode(...)
#define checkNoEntry(...)
#define checkNoReentry(...)
#define checkNoRecursion(...)

void UE_emscripten_log(int flags, const char16_t* format, ...);

// we need to not inline this because then you can't use setjmp in the same function as a check()
void UE_wasm_break_msg(const char* msg, const char* file, int line);

#define check(expr)			{ if (!(expr)) { \
		emscripten_log(255, "Expression '" #expr "' failed in " __FILE__ ":" UE_STRINGIZE(__LINE__) "!\n"); \
		UE_wasm_break_msg(#expr, __FILE__, __LINE__); \
	} \
}
#define checkf(expr, fmt, ...)	{ if (!(expr)) { \
		emscripten_log(255, "Expression '" #expr "' failed in " __FILE__ ":" UE_STRINGIZE(__LINE__) "!\n"); \
		UE_emscripten_log(255, fmt, ##__VA_ARGS__); \
		FDebug::AssertFailed( #expr, __FILE__, __LINE__, nullptr, fmt, ##__VA_ARGS__ ); \
		UE_wasm_break_msg(#expr, __FILE__, __LINE__); \
	} \
	CA_ASSUME(expr); \
}
#define verify(expr)		{ if(!(expr)) {\
		emscripten_log(255, "Expression '" #expr "' failed in " __FILE__ ":" UE_STRINGIZE(__LINE__) "!\n"); \
		UE_wasm_break_msg(#expr, __FILE__, __LINE__); \
	} \
}
#define verifyf(expr, fmt, ...)	{ if(!(expr)) { \
		emscripten_log(255, "Expression '" #expr "' failed in " __FILE__ ":" UE_STRINGIZE(__LINE__) "!\n"); \
		UE_emscripten_log(255, fmt, ##__VA_ARGS__); \
		UE_wasm_break_msg(#expr, __FILE__, __LINE__); \
	} \
}

#endif
