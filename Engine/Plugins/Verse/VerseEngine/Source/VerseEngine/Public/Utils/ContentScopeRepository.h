// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"
#include "VerseContentScope.h"

#include "ContentScopeRepository.generated.h"

class FReferenceCollector;
class FEntityContentScopeUtils;
class UContentScopeRepository;

namespace verse
{
	class content_scope_component;
	class FContentScope;
	class FContentScopeGuard;
}

template<class ScopeType>
class TContentScopeGuard
{
public:
	TContentScopeGuard(UContentScopeRepository* Repository, const ScopeType* Owner) { static_assert(false, "Must define a specialized scope guard for all supported types"); }
	~TContentScopeGuard() { static_assert(false, "Must define a specialized scope guard for all supported types"); }

	TContentScopeGuard(const TContentScopeGuard&) = delete;
	TContentScopeGuard(TContentScopeGuard&&) = delete;
	TContentScopeGuard& operator=(const TContentScopeGuard&) = delete;
	TContentScopeGuard& operator=(TContentScopeGuard&&) = delete;
};

UCLASS(MinimalAPI)
class UContentScopeRepository : public UObject
{
	GENERATED_BODY()

public:

	VERSEENGINE_API UContentScopeRepository();
	VERSEENGINE_API UContentScopeRepository(FVTableHelper& Helper);
	VERSEENGINE_API ~UContentScopeRepository();

	VERSEENGINE_API void Init();
	VERSEENGINE_API void Shutdown();

	VERSEENGINE_API void Unregister(const UObject* Object);

	// For backwards compatibility, references to the old type will default to the same behavior
	using FScopeGuard = TContentScopeGuard<UObject>;

private:

	template<class ScopeType> friend class TContentScopeGuard;
	friend class FEntityContentScopeUtils;
	friend class verse::content_scope_component;

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	void RemoveScopesOfGCedOwners();

	TMap<FObjectKey, TSharedRef<verse::FContentScope>> Repository;
};

template<>
class TContentScopeGuard<UObject>
{
public:
	TContentScopeGuard(UContentScopeRepository* InRepository, const UObject* Owner)
	{
		if (InRepository != nullptr && ensureAlwaysMsgf(Owner != nullptr, TEXT("Content Scope must have a valid Owner.")))
		{
			UWorld* World = Owner->GetWorld();
			TSharedPtr<verse::FContentScope> ContentScope;

			TSharedRef<verse::FContentScope>* FoundContentScope = InRepository->Repository.Find(Owner);
			if (FoundContentScope && FoundContentScope->Get().ShouldExecuteCodeWithThisScope())
			{
				ContentScope = *FoundContentScope;
			}
			else
			{
				// If an earlier content scope for this owner has already been terminated, then we will throw away the old scope here and acquire a new one for this request.
				ContentScope = verse::MakeContentScope(Owner);
			
				// We regrettably have to set the owner here so that creative devices are able to find an appropriate playspace. We don't want to do this going forward however. See e.g. https://jira.it.epicgames.com/browse/FORT-710083
				// Fortunately this should resolve itself once we subtype creative devices to entity/prefab and integrate them more tightly with SceneGraph.
				ContentScope->SetOwner(Owner);
				InRepository->Repository.Add(Owner, ContentScope.ToSharedRef());
			}

			if (ContentScope.IsValid())
			{
				OwnerRef = Owner;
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
				const UObject* const Owner)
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
				// be wrong because shared references are increment eagerly within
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
	TWeakObjectPtr<const UObject> OwnerRef;
	bool IsPushed = false;
};

template<class ScopeType>
[[nodiscard]] VERSEENGINE_API TContentScopeGuard<ScopeType> MakeContentScopeGuard(UContentScopeRepository* InRepository, const ScopeType* Owner);

template<>
[[nodiscard]] VERSEENGINE_API TContentScopeGuard<UObject> MakeContentScopeGuard<UObject>(UContentScopeRepository* InRepository, const UObject* Owner);
