// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphContext.h"

#include "Entity.h"
#include "EntityContentScopeGuard.h"
#include "HAL/IConsoleManager.h"

#include "SceneGraphScope.h"

#include "Utils/ContentScopeRepository.h"

// Under USING_CODE_ANALYSIS the ensure variants expand identically, so PVS-Studio sees equivalent branches.
//-V:ENSURE_COND_MSG_F:523
#define ENSURE_COND_MSG_F(InExpression, InFormat, ...) do {											\
if (GSceneGraphVerifyContextAlwaysEnsure)															\
{																									\
	ensureAlwaysMsgf(InExpression, InFormat, ##__VA_ARGS__);										\
}																									\
else																								\
{																									\
	ensureMsgf(InExpression, InFormat, ##__VA_ARGS__);												\
}																									\
} while (0)

namespace UE::SceneGraphAPI
{
	bool GSceneGraphVerifyContextAlwaysEnsure = false;
	FAutoConsoleVariableRef CVarSceneGraphVerifyContextAlwaysEnsure(
		TEXT("SceneGraphScope.VerifyContextAlwaysEnsure"),
		GSceneGraphVerifyContextAlwaysEnsure,
		TEXT("Always ensure for Scene Graph Context values"),
		ECVF_Default);

	FSceneGraphContext::FSceneGraphContext(bool InCachingEnabled)
		: bIsCachingEnabled(InCachingEnabled)
	{
		if (bIsCachingEnabled)
		{
			CachedContentScopeRepository = UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository();
		}
	}

	void FSceneGraphContext::SetScopeOwnerAndContentScope(const verse::entity* InScopeOwner, TWeakPtr<verse::FContentScope> InContentScope)
	{
		if (!bIsCachingEnabled)
		{
			return;
		}

		CachedContentScopeOwner = InScopeOwner;
		CachedContentScope = InContentScope;
	}

	FString FSceneGraphContext::ToString() const
	{
		return FString::Printf(
			TEXT("EntityRegistry [%p], ContentScopeRepository [%p], CachedContentScope [%p], CachedContentScopeOwner [%p], CurrentWorld [%p], LastProcessedEntity [%p]"),
			CachedEntityRegistry,
			CachedContentScopeRepository,
			CachedContentScope.Pin().Get(),
			CachedContentScopeOwner,
			CurrentWorld,
			LastProcessedEntity
		);
	}

	void FSceneGraphContext::ResolveAndCompareValues(TNotNull<const verse::entity*> Entity, const UWorld* InWorld) const
	{
		const UWorld* ResolvedWorld = InWorld ? InWorld : Entity->GetWorld();

		// Compare the worlds
		{
			ENSURE_COND_MSG_F(ResolvedWorld == CurrentWorld,
				TEXT("Context's World(%p) doesn't match the Resolved World(%p)"),
				CurrentWorld,
				ResolvedWorld);
		}

		// Entity Registry
		{
			const UEntityRegistryBase* ResolvedEntityRegistryBase = ResolvedWorld ? UEntityRegistryBase::GetFromWorld(ResolvedWorld) : nullptr;
			const UEntityRegistryBase* ContextEntityRegistryBase = GetEntityRegistry();
			ENSURE_COND_MSG_F(ResolvedEntityRegistryBase == ContextEntityRegistryBase,
				TEXT("Context's Entity Registry(%p) doesn't match the Resolved Entity Registry(%p)"),
				ContextEntityRegistryBase,
				ResolvedEntityRegistryBase);
		}
	}

	void FSceneGraphContext::CompareContentScopeOwnerValues(const verse::entity* InResolvedScopeOwner) const
	{
		if (GIsReinstancing)
		{
			return;
		}

		// Content Scope Repository
		{
			const UContentScopeRepository* ResolvedContentScopeRepository = UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository();
			const UContentScopeRepository* ContextContentScopeRepository = GetContentScopeRepository();

			ENSURE_COND_MSG_F(ResolvedContentScopeRepository == ContextContentScopeRepository,
				TEXT("Context's Content Scope Repository(%p) doesn't match the Resolved Content Scope Repository(%p)"),
				ContextContentScopeRepository,
				ResolvedContentScopeRepository);
		}

		// Find the content scope owners
		{
			ENSURE_COND_MSG_F(InResolvedScopeOwner == CachedContentScopeOwner,
				TEXT("Context's Content Scope Owner(%p) doesn't match the Resolved Content Scope Owner(%p)"),
				CachedContentScopeOwner,
				InResolvedScopeOwner);
		}
	}
}

#undef ENSURE_COND_MSG_F

