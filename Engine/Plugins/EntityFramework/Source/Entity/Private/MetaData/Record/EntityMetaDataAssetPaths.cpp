// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Record/EntityMetaDataAssetPaths.h"

#if WITH_EDITORONLY_DATA

#include "Assets/AssetTypes.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

FSoftObjectPath Record::GetEffectiveAssetPath(const UObject* InObject)
{
	if (InObject == nullptr)
	{
		return FSoftObjectPath();
	}
	const UVerseAssetPtr* Asset = Cast<UVerseAssetPtr>(InObject);
	if (Asset == nullptr)
	{
		return FSoftObjectPath(InObject);
	}
	// The wrapper's only path, the one its package saves and loading gives (AssetForEditor), including after a direct write of it
	FSoftObjectPath Path = Asset->GetSoftObjectPath();
	if (Path.IsNull())
	{
		// A material wrapper with no path takes its class's MaterialPath, as loading gives it (RecordLoadingRules::GetMaterialPathFallback)
		Path = RecordLoadingRules::GetMaterialPathFallback(*InObject);
	}
	return Path;
}

FSoftObjectPath Record::GetAssetPathValue(const UScriptStruct& InType, const void* InValue)
{
	const FSoftObjectProperty* Field = CastField<FSoftObjectProperty>(InType.FindPropertyByName(Generated::GetAssetPathFieldName()));
	return Field != nullptr && InValue != nullptr ? Field->GetPropertyValue_InContainer(InValue).ToSoftObjectPath() : FSoftObjectPath();
}

bool Record::SetAssetPathValue(const UScriptStruct& InType, const FSoftObjectPath& InPath, void* InOutValue)
{
	const FSoftObjectProperty* Field = CastField<FSoftObjectProperty>(InType.FindPropertyByName(Generated::GetAssetPathFieldName()));
	if (Field == nullptr || InOutValue == nullptr)
	{
		return false;
	}
	Field->SetPropertyValue_InContainer(InOutValue, FSoftObjectPtr(InPath));
	return true;
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
