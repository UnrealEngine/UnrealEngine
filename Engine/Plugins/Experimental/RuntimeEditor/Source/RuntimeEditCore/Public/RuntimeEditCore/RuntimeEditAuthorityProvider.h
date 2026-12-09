// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/World.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCore/RuntimeEditAuthority.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectKey.h"

#include <type_traits>

namespace UE::RuntimeEdit
{
	/**
	 * A provider keeping one TAuthority per world it serves: made on the first FindAuthority for that world unless the world is tearing
	 * down, released when the world is cleaned up. Game thread only.
	 *
	 * It does not register itself: the module that owns the authority holds the provider and, declared after it, an
	 * FAuthorityProviderRegistration of it. That way nobody finds the provider before it is fully made or once it starts going away.
	 */
	template <typename TAuthority>
	class TAuthorityProvider : public IAuthorityProvider
	{
		static_assert(std::is_base_of_v<IAuthority, TAuthority>, "TAuthorityProvider makes IAuthority types only.");

	public:
		TAuthorityProvider()
		{
			WorldCleanupHandle = FWorldDelegates::OnPostWorldCleanup.AddRaw(this, &TAuthorityProvider::HandlePostWorldCleanup);
		}

		virtual ~TAuthorityProvider() override
		{
			FWorldDelegates::OnPostWorldCleanup.Remove(WorldCleanupHandle);
		}

		TAuthorityProvider(const TAuthorityProvider&) = delete;
		TAuthorityProvider& operator=(const TAuthorityProvider&) = delete;

		virtual IAuthority* FindAuthority(UWorld& World) override final
		{
			if (!ShouldServeWorld(World))
			{
				return nullptr;
			}

			const TObjectKey<UWorld> WorldKey(&World);
			if (const TUniquePtr<TAuthority>* Existing = Authorities.Find(WorldKey); Existing && Existing->IsValid())
			{
				return Existing->Get();
			}

			if (World.bIsTearingDown)
			{
				return nullptr;
			}

			TUniquePtr<TAuthority> Created = CreateAuthority(World);
			TAuthority* Authority = Created.Get();
			if (Authority)
			{
				Authorities.Add(WorldKey, MoveTemp(Created));
			}
			return Authority;
		}

		/** Releases World's authority, and those of worlds already collected. Each is destroyed once this provider no longer holds it. */
		void ReleaseWorld(UWorld& World)
		{
			TArray<TUniquePtr<TAuthority>> Released;
			for (auto It = Authorities.CreateIterator(); It; ++It)
			{
				const UWorld* AuthorityWorld = It.Key().ResolveObjectPtr();
				if (!AuthorityWorld || AuthorityWorld == &World)
				{
					Released.Add(MoveTemp(It.Value()));
					It.RemoveCurrent();
				}
			}
		}

	protected:
		/** Whether this provider runs the edits of World: a server's game world, an editor world, or both. */
		virtual bool ShouldServeWorld(UWorld& World) const = 0;

		/** Makes World's authority. Default: TAuthority(World); override it for an authority that needs more than its world. */
		virtual TUniquePtr<TAuthority> CreateAuthority(UWorld& World)
		{
			if constexpr (std::is_constructible_v<TAuthority, UWorld&>)
			{
				return MakeUnique<TAuthority>(World);
			}
			else
			{
				ensureMsgf(false, TEXT("TAuthorityProvider cannot make its authority from a world alone: override CreateAuthority."));
				return nullptr;
			}
		}

	private:
		void HandlePostWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
		{
			if (World)
			{
				ReleaseWorld(*World);
			}
		}

		TMap<TObjectKey<UWorld>, TUniquePtr<TAuthority>> Authorities;
		FDelegateHandle WorldCleanupHandle;
	};
}
