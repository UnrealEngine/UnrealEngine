// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ContentScopeComponent.h"
#include "Entity.h"
#include "Templates/SharedPointer.h"
#include "Utils/ContentScopeRepository.h"

#define UE_API ENTITY_API

namespace UE::SceneGraphAPI
{
	class FSceneGraphContext;
}

class FEntityContentScopeUtils
{
public:

	UE_API static const verse::entity* FindSafeContentScopeOwner(UContentScopeRepository* InRepository, const verse::entity* Entity);
	UE_API static verse::content_scope_component* FindContentScopeComponent(const verse::entity* Entity);
};

/**
 * Content scope guard for entities that won't create its own content scopes by default. It will search up the
 * entity hierarchy until it discovers an entity with an associated content scope, only creating a new scope as a fallback
 * to avoid an unrecoverable error.
*/
template<>
class TContentScopeGuard<verse::entity>
{
public:
	TContentScopeGuard(UContentScopeRepository* InRepository, const verse::entity* Owner)
	{
		TPair<const verse::entity*, TSharedPtr<verse::FContentScope>> ScopeOwnerAndContentScope = ResolveScopeOwnerAndContentScope(InRepository, Owner);

		const verse::entity* ScopeOwner = ScopeOwnerAndContentScope.Key;
		TSharedPtr<verse::FContentScope> ContentScope = ScopeOwnerAndContentScope.Value;

		if (ContentScope.IsValid())
		{
			OwnerRef = ScopeOwner;
			Repository = InRepository;
			ScopeGuard = MakeUnique<verse::FContentScopeGuard>(ContentScope.ToSharedRef());
			IsPushed = true;
		}
	}

	UE_API explicit TContentScopeGuard(UE::SceneGraphAPI::FSceneGraphContext& Context);

	~TContentScopeGuard()
	{
		struct Helper final
		{
			static void RemoveIfUnique(
				UContentScopeRepository* const Repository,
				const verse::entity* const Owner)
			{
				if (TSharedRef<verse::FContentScope>* FoundContentScope = Repository->Repository.Find(Owner))
				{
					if (FoundContentScope->IsUnique() == true && (*FoundContentScope)->HasContent() == false)
					{
						Repository->Unregister(Owner);
					}
				}
			}
		};

		if (IsPushed)
		{
			ScopeGuard.Reset();

			if (AutoRTFM::IsClosed())
			{
				// In a transaction the `IsUnique` check will overwhelmingly likely
				// be wrong because shared references are incremented eagerly within
				// a transaction, but deferred decrements are performed to allow us
				// to correctly rollback on-abort. To get around this we defer
				// actually removing things from the repository until the
				// transaction ends successfully in a commit.
				AutoRTFM::OnCommit([Repository = Repository, OwnerRef = OwnerRef]
				{
					check(Repository.IsValid());

					Helper::RemoveIfUnique(Repository.Get(), OwnerRef.Get());
				});
			}
			else
			{
				Helper::RemoveIfUnique(Repository.Get(), OwnerRef.Get());
			}
		}
	}

	TContentScopeGuard(const TContentScopeGuard&) = delete;
	TContentScopeGuard(TContentScopeGuard&&) = delete;
	TContentScopeGuard& operator=(const TContentScopeGuard&) = delete;
	TContentScopeGuard& operator=(TContentScopeGuard&&) = delete;

private:
	/**
	 * Resolves the content scope owner and its content scope by walking up the entity chain starting from Owner.
	 * Starts a new content scope from the owner's content scope component if none is active, creating one as a last resort.
	 */
	UE_API static TPair<const verse::entity*, TSharedPtr<verse::FContentScope>> ResolveScopeOwnerAndContentScope(UContentScopeRepository* InRepository, const verse::entity* Owner);

private:

	TUniquePtr<verse::FContentScopeGuard> ScopeGuard;
	TWeakObjectPtr<UContentScopeRepository> Repository;
	TWeakObjectPtr<const verse::entity> OwnerRef;
	bool IsPushed = false;
};

template<>
[[nodiscard]] UE_API TContentScopeGuard<verse::entity> MakeContentScopeGuard<verse::entity>(UContentScopeRepository* InRepository, const verse::entity* Owner);

#undef UE_API
