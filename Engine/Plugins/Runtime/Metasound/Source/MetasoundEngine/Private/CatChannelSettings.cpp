// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatChannelSettings.h"

#include "CatChannelSchemaSet.h"

UCatChannelSettings::UCatChannelSettings()
{
	// CDO default so the provider resolves even when no project ini overrides it. The path matches the
	// asset authored by the CatChannelSchemaMigration commandlet in the Metasound plugin
	// content. Config (DefaultMetaSound.ini) may override this.
	SchemaSet = TSoftObjectPtr<UCatChannelSchemaSet>(
		FSoftObjectPath(TEXT("/Metasound/Schemas/ChannelAgnostic/CatChannelSchemaSet.CatChannelSchemaSet")));
}

FName UCatChannelSettings::GetCategoryName() const
{
	// Group under the Audio category in Project Settings (alongside other audio settings).
	return FName(TEXT("Audio"));
}
