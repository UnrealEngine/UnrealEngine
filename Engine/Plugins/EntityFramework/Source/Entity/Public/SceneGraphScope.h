// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"

#include "SceneGraphContext.h"

#define UE_API ENTITY_API

class UWorld;

namespace verse
{
class entity;
}

#if UE_BUILD_SHIPPING
#define SG_SCOPE_NAME(FunctionName) nullptr
#else
#define SG_SCOPE_NAME(FunctionName) TEXT(#FunctionName)
#endif

namespace UE::SceneGraphAPI
{
	enum class EContextReuseResult : uint8;

	/**
	* The scene graph scope is a way to make FSceneGraphContext resolve and cache subsystems and content scope owner.
	* This allows subsequent calls to just reuse the cached values from the Scene Graph
	*/
	struct FSceneGraphScope
	{
	public:
		UE_API static bool IsCachingEnabled();

		UE_API static bool IsVerifyingCachedValues();

		UE_API static bool IsVerifyingWithLogs();

	public:
		UE_NONCOPYABLE(FSceneGraphScope)

		UE_API FSceneGraphScope(
			const TCHAR* ScopeNameString,
			TNotNull<const verse::entity*> Entity,
			const UWorld* World = nullptr
		);

		UE_API ~FSceneGraphScope();

		/** Returns resolved and cached context at the time of construction. */
		UE_API const FSceneGraphContext& GetContext() const;

		/** Returns the active context for this scope. */
		UE_API FSceneGraphContext& GetMutableContext();

	private:
		/**
		* Checks if the previous context could be used as is or do some members need refreshing.
		* That information is captured in the EContextReuseResult enum.
		*/
		EContextReuseResult CanReusePreviousContext(TNotNull<const verse::entity*> Entity, const UWorld* World) const;

	private:
		// Stores the cached context.
		TOptional<FSceneGraphContext> Context;

		// Stores the previous active context to restore at destruction.
		FSceneGraphContext* PreviousActiveContext = nullptr;
	};
}

#undef UE_API
