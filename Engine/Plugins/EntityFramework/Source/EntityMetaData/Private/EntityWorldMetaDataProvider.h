// Copyright Epic Games, Inc. All Rights Reserved.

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
