// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityVerseInstancePathProvider.h"

#include "Component.h"
#include "Entity.h"
#include "LevelEntity.h"
#include "VerseMessageCustomizations.h"

namespace UE::EntityEditor
{
	class FEntityVerseInstancePathProvider : public IVerseInstanceMessagePathProvider
	{
	public:
		virtual bool TryAdvance(const UObject* InObject, FName& OutPropertyName, const UObject*& OutContainingObject) const override
		{
			// SPECIAL CASE: verse::entity - either nested in another entity or at the root.
			if (const verse::entity* CurrentEntity = Cast<verse::entity>(InObject))
			{
				// TODO: Is GetParent the correct thing here? It's always nullptr
				const verse::entity* ContainingEntity = CurrentEntity->GetParentNative();
				if (!ContainingEntity)
				{
					ContainingEntity = Cast<verse::entity>(CurrentEntity->GetOuter());
				}

				if (ContainingEntity)
				{
					// entity inside an entity
					OutPropertyName = CurrentEntity->GetFName();
					OutContainingObject = ContainingEntity;
					return true;
				}

				// No containing entity: leave it to the caller's general property walk.
				return false;
			}

			// SPECIAL CASE: verse::component on a verse::entity.
			if (const verse::component* CurrentComponent = Cast<verse::component>(InObject))
			{
				if (const verse::entity* ContainingEntity = CurrentComponent->GetEntity())
				{
					// Find the component on the entity
					const verse::component* FoundComponent = ContainingEntity->GetComponentByType(CurrentComponent->GetClass());
					if (FoundComponent == CurrentComponent)
					{
						OutPropertyName = CurrentComponent->GetFName();
						OutContainingObject = ContainingEntity;
						return true;
					}
				}

				return false;
			}

			return false;
		}

		virtual EVerseInstancePathRoot ClassifyRoot(const UObject* InObject) const override
		{
			if (InObject->IsA<verse::level_entity>())
			{
				return EVerseInstancePathRoot::Root;
			}

			if (InObject->IsA<verse::entity>())
			{
				// Entities are allowed and need to be called out because the root entity isn't based in a UVerseClass
				return EVerseInstancePathRoot::NotRoot;
			}

			return EVerseInstancePathRoot::Unhandled;
		}
	};

	TSharedRef<IVerseInstanceMessagePathProvider> MakeVerseInstancePathProvider()
	{
		return MakeShared<FEntityVerseInstancePathProvider>();
	}
}
