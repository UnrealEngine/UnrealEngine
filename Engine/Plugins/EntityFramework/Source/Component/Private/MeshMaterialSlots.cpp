// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/MeshMaterialSlots.h"

#include "Assets/AssetTypes.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMVerseClass.h"

namespace UE::SceneGraph::MeshMaterialSlots
{

#if WITH_EDITORONLY_DATA

namespace Private
{

/** Each slot reader owned by pointer, so that it keeps its address when the map grows. Game thread only, as the public functions say. */
static TMap<FName, TUniquePtr<FSlotReader>>& GetSlotReaders()
{
	checkf(IsInGameThread(), TEXT("The material slot reader registry is game thread only"));
	static TMap<FName, TUniquePtr<FSlotReader>> SlotReaders;
	return SlotReaders;
}

} // namespace Private

void RegisterSlotReader(FName InAssetClassName, FSlotReader InSlotReader)
{
	Private::GetSlotReaders().Add(InAssetClassName, MakeUnique<FSlotReader>(MoveTemp(InSlotReader)));
}

void UnregisterSlotReader(FName InAssetClassName)
{
	Private::GetSlotReaders().Remove(InAssetClassName);
}

const FSlotReader* FindSlotReader(const UObject& InAsset)
{
	const TUniquePtr<FSlotReader>* SlotReader = Private::GetSlotReaders().Find(InAsset.GetClass()->GetFName());
	return SlotReader != nullptr ? SlotReader->Get() : nullptr;
}

int32 GetNumSlots(const UObject& InAsset)
{
	const FSlotReader* SlotReader = FindSlotReader(InAsset);
	return SlotReader != nullptr && SlotReader->GetNumSlots ? SlotReader->GetNumSlots(InAsset) : 0;
}

int32 GetSlotIndex(const UObject& InAsset, FName InSlotName)
{
	const FSlotReader* SlotReader = FindSlotReader(InAsset);
	return SlotReader != nullptr && SlotReader->GetSlotIndex ? SlotReader->GetSlotIndex(InAsset, InSlotName) : INDEX_NONE;
}

UMaterialInterface* GetSlotMaterial(const UObject& InAsset, int32 InSlotIndex)
{
	const FSlotReader* SlotReader = FindSlotReader(InAsset);
	return SlotReader != nullptr && SlotReader->GetSlotMaterial ? SlotReader->GetSlotMaterial(InAsset, InSlotIndex) : nullptr;
}

#endif // WITH_EDITORONLY_DATA

bool IsSlotField(const FProperty& InProperty)
{
	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(&InProperty);
	if (ObjectProperty == nullptr || ObjectProperty->PropertyClass == nullptr || !ObjectProperty->PropertyClass->IsChildOf<verse::material>() || !InProperty.HasAnyPropertyFlags(CPF_Net))
	{
		return false;
	}
	const UVerseClass* OwnerClass = Cast<UVerseClass>(InProperty.GetOwnerClass());
	return OwnerClass != nullptr && !OwnerClass->IsNativeBound();
}

} // namespace UE::SceneGraph::MeshMaterialSlots
