// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/TopLevelAssetPath.h"

namespace UE::EntityMetaData
{
	/**
	 * Makes the metadata of an entity class available before entities of that class are read. The package scan calls it
	 * for every class it meets (the class of each instance, and the parent class of a prefab's class default object) before
	 * reading any metadata struct of the package, so that when an entity's metadata is read its whole class chain is already
	 * present, which is what applying the entity's overrides on top of its class metadata will need.
	 */
	class IEntityClassMetaDataProvider
	{
	public:
		virtual ~IEntityClassMetaDataProvider() = default;
		virtual void EnsureClassMetaData(const FTopLevelAssetPath& ClassPath) = 0;
	};
}
