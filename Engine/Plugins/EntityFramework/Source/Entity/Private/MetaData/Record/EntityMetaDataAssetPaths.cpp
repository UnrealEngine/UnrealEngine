// Copyright Epic Games, Inc. All Rights Reserved.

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
	// The wrapper's resolved path is a name the VerseAssets plugin keeps; it is read as a path here, never built into a new name
	const FName ResolvedPath = Asset->GetAssetPath();
	FSoftObjectPath Path(ResolvedPath.IsNone() ? FString() : ResolvedPath.ToString());
	// AssetForEditor is the path the package saves and loading rebuilds the wrapper from (UVerseAssetPtr::UpdateSoftObjectPtr); the
	// resolved path GetAssetPath returns is a cache, brought up to date only by the next read of the wrapper. After a direct write of
	// AssetForEditor (a property importer, a text paste, a tool), the two differ until then: AssetForEditor is what loading gives.
	// @todo_sg_metadata read the synced path through a const accessor of UVerseAssetPtr (agreed with the VerseAssets owners) instead of
	// comparing the two copies here; add a parity case that writes AssetForEditor directly on an instance's wrapper, saves, and loads.
	if (!Asset->AssetForEditor.IsNull() && Asset->AssetForEditor.ToSoftObjectPath() != Path)
	{
		Path = Asset->AssetForEditor.ToSoftObjectPath();
	}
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
