// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"

#include "ISolarisModule.h"

#include "SceneGraph.entity_prefab.gen.h"

namespace verse {


	class entity_prefab : public asset
	{
		ENTITY_PREFAB_BODY()

	public:

		ENTITY_API virtual UClass* GetAssetStaticClass() const override;
	};

namespace EntityPrefabAssetReflection {

	AUTORTFM_DISABLE void Register();
	AUTORTFM_DISABLE void Unregister();
}

}
