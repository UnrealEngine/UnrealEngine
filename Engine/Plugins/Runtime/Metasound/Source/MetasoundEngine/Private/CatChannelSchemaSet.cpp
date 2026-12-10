// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatChannelSchemaSet.h"

#include "TypeFamily/ChannelTypeFamily.h"

void UCatChannelSchemaSet::ConvertToSchemas(
	TArray<FCatDiscreteDataSchema>& OutDiscrete,
	TArray<FCatSoundfieldDataSchema>& OutSoundfield,
	TArray<FCatCompositeDataSchema>& OutComposite) const
{
	OutDiscrete.Reset();
	OutSoundfield.Reset();
	OutComposite.Reset();

	for (const TInstancedStruct<FCatDataTypeSchema>& Entry : Schemas)
	{
		if (!Entry.IsValid())
		{
			continue;
		}

		// Dispatch on the concrete struct type and copy the whole struct (no field-by-field mapping, so
		// nothing can silently drift). FamilyType is stamped from the family's own name here so authored
		// assets need not set it and it can never disagree with the concrete type.
		const UScriptStruct* Type = Entry.GetScriptStruct();
		if (Type == FCatDiscreteDataSchema::StaticStruct())
		{
			FCatDiscreteDataSchema& Schema = OutDiscrete.Add_GetRef(Entry.Get<FCatDiscreteDataSchema>());
			Schema.FamilyType = Audio::FDiscreteChannelTypeFamily::GetFamilyTypeName();
		}
		else if (Type == FCatSoundfieldDataSchema::StaticStruct())
		{
			FCatSoundfieldDataSchema& Schema = OutSoundfield.Add_GetRef(Entry.Get<FCatSoundfieldDataSchema>());
			Schema.FamilyType = Audio::FSoundfieldChannelTypeFamily::GetFamilyTypeName();
		}
		else if (Type == FCatCompositeDataSchema::StaticStruct())
		{
			FCatCompositeDataSchema& Schema = OutComposite.Add_GetRef(Entry.Get<FCatCompositeDataSchema>());
			Schema.FamilyType = Audio::FCompositeChannelTypeFamily::GetFamilyTypeName();
		}
	}
}
