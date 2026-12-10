// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::Core
{
struct FWeakVersePath;
}

namespace Verse
{
class IEngineEnvironment;

class VerseVM
{
public:
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	COREUOBJECT_API static void Startup();
	COREUOBJECT_API static void Shutdown();
	COREUOBJECT_API static bool IsStarted();
#endif // WITH_VERSE_VM
	COREUOBJECT_API static IEngineEnvironment* GetEngineEnvironment();
	COREUOBJECT_API static void SetEngineEnvironment(IEngineEnvironment* Environment);
	COREUOBJECT_API static bool IsUHTGeneratedVerseVNIObject(UObject* Object);

	/**
	 * Returns true if the Verse code that called into the currently-executing native function can access epic_internal.
	 */
	COREUOBJECT_API static bool CanCallerAccessEpicInternal(int32 CallerDepth = 1);

	/**
	 * Returns the Verse path of the Verse code that called into the currently-executing native function, or an invalid path if there is none.
	 * Code in a class body, such as a class's blocks, has no function path of its own and reports the class's path.
	 */
	COREUOBJECT_API static UE::Core::FWeakVersePath GetCallerVersePath(int32 CallerDepth = 1);
};

// Starts and stops the Verse runtime the build has: the VM, or the execution context without it.
COREUOBJECT_API void StartupRuntime();
COREUOBJECT_API void ShutdownRuntime();

// The Verse VM has its own version for FORCEINLINE. The Verse VM is careful about using this
// in places where inlining measurably improves performance.
#if UE_BUILD_DEBUG
#define V_FORCEINLINE inline
#elif PLATFORM_COMPILER_CLANG
#define V_FORCEINLINE inline __attribute__((always_inline))
#else
#define V_FORCEINLINE __forceinline
#endif // UE_BUILD_DEBUG

#if PLATFORM_COMPILER_CLANG
#define V_LAMBDA_FORCEINLINE __attribute__((always_inline))
#else
#define V_LAMBDA_FORCEINLINE
#endif

#if !PLATFORM_COMPILER_CLANG
#define V_INLINE_UNLESS_DEBUG_BUILD
#elif UE_BUILD_DEBUG
#define V_INLINE_UNLESS_DEBUG_BUILD [[clang::noinline]]
#else
#define V_INLINE_UNLESS_DEBUG_BUILD [[clang::always_inline]]
#endif

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#define V_AUTORTFM_OPEN AUTORTFM_OPEN
#else
#define V_AUTORTFM_OPEN
#endif

#if defined(__INTELLISENSE__)
#define V_PRESERVE_NONE
#else
#define V_PRESERVE_NONE __attribute__((preserve_none))
#endif

#if defined(__INTELLISENSE__)
#define V_NOSTACKPROT
#elif PLATFORM_COMPILER_CLANG
#define V_NOSTACKPROT __attribute__((no_stack_protector))
#else
#define V_NOSTACKPROT __declspec(safebuffers)
#endif

const FName InternalCodegenAssetRegistryTagName("VerseInternalCodegen");

// The symbol is alleged to be cold by its author.
#define V_COLD UE_COLD

// PGO optimized the symbol to be cold, and so we've pulled that optimization into all builds.
#define V_PGO_COLD UE_COLD

// PGO optimized the call to always be inlined, and so we've pulled that optimization into all builds.
#define V_PGO_CALLSITE_FORCEINLINE CALLSITE_FORCEINLINE

// PGO optimized the function to always be inlined, and so we've pulled that optimization into all builds.
#define V_PGO_FORCEINLINE FORCEINLINE

// PGO optimized the condition to be unlikely, and so we've pulled that optimization into all builds.
#define V_PGO_UNLIKELY(...) UNLIKELY(__VA_ARGS__)

// PGO optimized the condition to be likely, and so we've pulled that optimization into all builds.
#define V_PGO_LIKELY(...) LIKELY(__VA_ARGS__)

} // namespace Verse
