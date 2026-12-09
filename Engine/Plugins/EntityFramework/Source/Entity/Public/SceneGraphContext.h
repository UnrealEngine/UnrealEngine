// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "EntityRegistryBase.h"
#include "EntityVerseEngineSubsystem.h"
#include "HAL/Platform.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"

#define UE_API ENTITY_API

class UEntityRegistryBase;
class UContentScopeRepository;
class UWorld;

namespace verse
{
class entity;
class FContentScope;
}

namespace UE::SceneGraphAPI
{
	/**
	* FSceneGraphContext is used to resolve the subsystems and cache them. Usually it is
	* used through the FSceneGraphScope, that would create and resolve the context if needed.
	* The reentrant SceneGraphScope would be using the previously resolved context saving the lookups.
	*/
	class FSceneGraphContext
	{
	public:
		UE_API explicit FSceneGraphContext(bool InCachingEnabled);

		inline UEntityRegistryBase* GetEntityRegistry() const
		{
			if (bIsCachingEnabled)
			{
				return CachedEntityRegistry;
			}

			return CurrentWorld ? UEntityRegistryBase::GetFromWorld(CurrentWorld) : nullptr;
		}

		inline UContentScopeRepository* GetContentScopeRepository() const
		{
			if (bIsCachingEnabled)
			{
				return CachedContentScopeRepository;
			}

			return UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository();
		}

		inline TSharedPtr<verse::FContentScope> GetContentScope() const
		{
			return bIsCachingEnabled ? CachedContentScope.Pin() : nullptr;
		}

		inline const verse::entity* GetContentScopeOwner() const
		{
			return bIsCachingEnabled ? CachedContentScopeOwner : nullptr;
		}

		UE_API void SetScopeOwnerAndContentScope(const verse::entity* InScopeOwner, TWeakPtr<verse::FContentScope> InContentScope);

		inline const verse::entity* GetLastProcessedEntity() const
		{
			return LastProcessedEntity;
		}

		UE_API void ResolveAndCompareValues(TNotNull<const verse::entity*> Entity, const UWorld* InWorld) const;
		UE_API void CompareContentScopeOwnerValues(const verse::entity* InResolvedScopeOwner) const;

		UE_API FString ToString() const;

	private:
		bool bIsCachingEnabled = false;

		UEntityRegistryBase* CachedEntityRegistry = nullptr;

		// Content Scope Requirements
		UContentScopeRepository* CachedContentScopeRepository = nullptr;
		TWeakPtr<verse::FContentScope> CachedContentScope = nullptr;
		const verse::entity* CachedContentScopeOwner = nullptr;

		// Context State Management
		const UWorld* CurrentWorld = nullptr;
		const verse::entity* LastProcessedEntity = nullptr;

		friend struct FSceneGraphScope;
	};
}

#undef UE_API
