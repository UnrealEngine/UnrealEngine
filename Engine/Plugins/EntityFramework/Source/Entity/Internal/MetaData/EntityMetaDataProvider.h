// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Entity MetaData access for the Entity module; a dependency from EntityMetaData onto Entity forces the reverse link to be virtual.
 */

#include "Containers/Array.h"
#include "Features/IModularFeature.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR

namespace verse { class entity; }

namespace UE::SceneGraphAPI
{
	/** An entity saved in its own package, outered to an entity of another package, or the removal of an inherited child of that entity */
	struct FExternalEntityFile
	{
		FName PackageName;

		/** None for a removal */
		FName EntityName;

		/** The package holds a removal placeholder (UOverrideRemovePlaceholder) instead of an entity */
		bool bRemovalPlaceholder = false;
	};

	/**
	 * Access to the entity metadata of authoring worlds, which knows the entities on disk, loaded or not. Registered as a modular feature
	 * by the EntityMetaData module.
	 * Only for the modules EntityMetaData depends on, which cannot depend on it in return. Every other module uses the EntityMetaData APIs directly.
	 */
	class IEntityMetaDataProvider : public IModularFeature
	{
	public:
		static FName GetModularFeatureName()
		{
			static const FName FeatureName(TEXT("EntityMetaDataProvider"));
			return FeatureName;
		}

		/**
		 * Adds to OutFiles the entities of Owner saved in their own packages on disk, and its removal placeholders.
		 * False when the entity metadata does not cover Owner: disabled, or Owner is outside an editor world.
		 */
		virtual bool ListExternalEntityFiles(TNotNull<const verse::entity*> Owner, TArray<FExternalEntityFile>& OutFiles) const = 0;
	};
}

#endif // WITH_EDITOR
