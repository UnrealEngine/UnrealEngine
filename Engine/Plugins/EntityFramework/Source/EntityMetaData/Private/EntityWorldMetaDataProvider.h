// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetaData/EntityMetaDataProvider.h"

#if WITH_EDITOR

namespace UE::EntityMetaData
{
	class FEntityWorldMetaDataProvider : public UE::SceneGraphAPI::IEntityMetaDataProvider
	{
	public:
		virtual bool ListExternalEntityFiles(TNotNull<const verse::entity*> Owner, TArray<UE::SceneGraphAPI::FExternalEntityFile>& OutFiles) const override;
	};
}

#endif // WITH_EDITOR
