// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/NotNull.h"
#include "Templates/SharedPointer.h"
#include "ToolsetRegistry/ToolsetJsonConverter.h"

class FJsonObject;
class FJsonValue;
class FProperty;

/**
 * Converts a Verse asset reference field, which stores a UVerseAssetPtr wrapper, to and from {"refPath": "<asset path>"}.
 * A `?asset` option is one field: unset reads as null, and clearing it unsets it rather than leaving an unbound wrapper.
 */
class FVerseAssetReferenceConverter : public UE::ToolsetRegistry::FToolsetJsonConverter
{
public:
	virtual FString GetName() const override;
	virtual bool CanConvertProperty(TNotNull<const FProperty*> Property) override;
	virtual TSharedPtr<FJsonObject> PropertyToJsonSchema(TNotNull<const FProperty*> Property) override;
	virtual TSharedPtr<FJsonValue> PropertyToDefault(TNotNull<const FProperty*> Property, const FString& DefaultString) override;
	virtual TSharedPtr<FJsonValue> PropertyToJsonData(TNotNull<FProperty*> Property, const void* Value) override;
	virtual UE::ToolsetRegistry::FToolsetJsonImportResult JsonDataToProperty(const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property, void* OutValue,
		const UE::ToolsetRegistry::FToolsetJsonImportContext& Context) override;
};
