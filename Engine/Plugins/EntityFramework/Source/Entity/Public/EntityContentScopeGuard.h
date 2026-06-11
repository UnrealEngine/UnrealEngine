// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ContentScopeComponent.h"
#include "Entity.h"
#include "Templates/SharedPointer.h"
#include "Utils/ContentScopeRepository.h"

class FEntityContentScopeUtils
{
public:

	ENTITY_API static const verse::entity* FindSafeContentScopeOwner(UContentScopeRepository* InRepository, const verse::entity* Entity);
	ENTITY_API static verse::content_scope_component* FindContentScopeComponent(const verse::entity* Entity);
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
		if (InRepository != nullptr && ensureAlwaysMsgf(Owner != nullptr, TEXT("Content Scope must have a valid Owner.")))
		{
			TSharedPtr<verse::FContentScope> ContentScope = nullptr;

			const verse::entity* ScopeOwner = Owner;

			// Walk the entity's ancestry to find the first entity eligible to serve as the owner of a content scope
			while(ScopeOwner)
			{
				// First check to see if there's an active content scope for the entity
				TSharedRef<verse::FContentScope>* FoundContentScope = InRepository->Repository.Find(ScopeOwner);
				if (FoundContentScope && FoundContentScope->Get().ShouldExecuteCodeWithThisScope())
				{
					ContentScope = FoundContentScope->ToSharedPtr();
					break;
				}

				// No content scope is active, so next see if they have a content scope component
				if (verse::content_scope_component* ContentScopeComponent = FEntityContentScopeUtils::FindContentScopeComponent(ScopeOwner))
				{
					// The component was found, so request a new content scope
					ContentScope = ContentScopeComponent->StartContentScope();
					check(ContentScope && ContentScope->ShouldExecuteCodeWithThisScope());
					break;
				}

				ScopeOwner = ScopeOwner->GetParentNative();
			}

			if (!ContentScope.IsValid())
			{
				// No valid content scope in the entity's ancestry. To avoid an unrecoverable error, create a temporary scope and report this as an error
				UE_LOGF(LogEntity, Error, "Found no content scope in %ls's ancestry. Creating a content scope for the entity as a last resort.", *(Owner->GetName()));

				ScopeOwner = Owner;
				ContentScope = verse::MakeContentScope(ScopeOwner);
			
				// We regrettably have to set the owner here so that creative devices are able to find an appropriate playspace. We don't want to do this going forward however. See e.g. https://jira.it.epicgames.com/browse/FORT-710083
				// Fortunately this should resolve itself once we subtype creative devices to entity/prefab and integrate them more tightly with SceneGraph.
				ContentScope->SetOwner(ScopeOwner);

				InRepository->Repository.Add(ScopeOwner, ContentScope.ToSharedRef());
			}

			if (ContentScope.IsValid())
			{
				OwnerRef = ScopeOwner;
				Repository = InRepository;
				ScopeGuard = MakeUnique<verse::FContentScopeGuard>(ContentScope.ToSharedRef());
				IsPushed = true;
			}
		}
	}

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

	TUniquePtr<verse::FContentScopeGuard> ScopeGuard;
	TWeakObjectPtr<UContentScopeRepository> Repository;
	TWeakObjectPtr<const verse::entity> OwnerRef;
	bool IsPushed = false;
};

template<>
[[nodiscard]] ENTITY_API TContentScopeGuard<verse::entity> MakeContentScopeGuard<verse::entity>(UContentScopeRepository* InRepository, const verse::entity* Owner);
