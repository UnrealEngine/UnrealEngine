// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeDescFactory.h"

#include "AssetRegistry/AssetData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "Templates/SubclassOf.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeDescFactory"

namespace UE::UAF
{
TMap<FTopLevelAssetPath, FUAFAnimNodeDataFactory::FInitializerInfo> FUAFAnimNodeDataFactory::AssetInitializers;
TArray<FTopLevelAssetPath> FUAFAnimNodeDataFactory::AllSupportedObjectClassPaths;

const FUAFAnimNodeDataFactory::FInitializerInfo* FUAFAnimNodeDataFactory::FindAssetInitializer(const UClass* Class)
{
	check(Class != nullptr);
	FInitializerInfo* InitializerInfo;
	const UClass* SearchClass = Class;
	do
	{
		InitializerInfo = AssetInitializers.Find(SearchClass->GetClassPathName());
		SearchClass = SearchClass->GetSuperClass();
	}
	while (InitializerInfo == nullptr && SearchClass != nullptr);
	return InitializerInfo;
}

FTopLevelAssetPath FUAFAnimNodeDataFactory::RegisterAsset(TSubScriptStructOf<FUAFAnimNodeDesc> AnimNodeDataType, UClass* ObjectClass, FAssetInitializer&& Initializer)
{
	const FTopLevelAssetPath ClassPathName = ObjectClass->GetClassPathName();
	
	// todo: we may want to support this for licensee overrides
	checkf(AssetInitializers.Contains(ClassPathName) == false, TEXT("Attempting to register type %s in UAF::FUAFAnimNodeDataFactory twice"), *ObjectClass->GetFullName());

	// A fixed descriptor type does not depend on the slot, so the initializer ignores it
	FChosenDescInitializer SlotInitializer = [Initializer = MoveTemp(Initializer)](UObject* Object, const FAssetFilterContext& Context)
		{
			return Initializer(Object);
		};

	AssetInitializers.Add(ClassPathName, FInitializerInfo(AnimNodeDataType, MoveTemp(SlotInitializer)));
	AllSupportedObjectClassPaths.Add(ClassPathName);
	return ClassPathName;
}

FTopLevelAssetPath FUAFAnimNodeDataFactory::RegisterAssetWithChosenDesc(TSubScriptStructOf<FUAFAnimNodeDesc> DeclaredDataType, UClass* ObjectClass, FChosenDescInitializer&& Initializer, FAssetFilter&& AssetFilter)
{
	const FTopLevelAssetPath ClassPathName = RegisterAsset(DeclaredDataType, ObjectClass, FAssetInitializer());

	FInitializerInfo& InitializerInfo = AssetInitializers.FindChecked(ClassPathName);
	InitializerInfo.Initializer = MoveTemp(Initializer);
	InitializerInfo.AssetFilter = MoveTemp(AssetFilter);

	return ClassPathName;
}

bool FUAFAnimNodeDataFactory::IsDescTypeAllowed(const UScriptStruct* DescType, const FAssetFilterContext& Context)
{
	return Context.bAllowModifiers || DescType == nullptr || !DescType->IsChildOf(FUAFModifierAnimNodeDesc::StaticStruct());
}

bool FUAFAnimNodeDataFactory::IsAllowedByInitializer(const FInitializerInfo& InitializerInfo, TFunctionRef<FAssetData()> MakeAssetData, const FAssetFilterContext& Context)
{
	if (InitializerInfo.AssetFilter)
	{
		return InitializerInfo.AssetFilter(MakeAssetData(), Context);
	}

	return IsDescTypeAllowed(InitializerInfo.AnimNodeDataType.Get(), Context);
}

bool FUAFAnimNodeDataFactory::IsAssetAllowed(const FAssetData& AssetData, const FAssetFilterContext& Context)
{
	const UClass* AssetClass = AssetData.GetClass();
	if (AssetClass == nullptr)
	{
		return false;
	}

	const FInitializerInfo* InitializerInfo = FindAssetInitializer(AssetClass);
	if (InitializerInfo == nullptr)
	{
		return false;
	}

	return IsAllowedByInitializer(*InitializerInfo, [&AssetData]() { return AssetData; }, Context);
}

bool FUAFAnimNodeDataFactory::IsAssetAllowed(const UObject* Asset, const FAssetFilterContext& Context)
{
	if (Asset == nullptr)
	{
		return false;
	}

	const FInitializerInfo* InitializerInfo = FindAssetInitializer(Asset->GetClass());
	if (InitializerInfo == nullptr)
	{
		return false;
	}

	return IsAllowedByInitializer(*InitializerInfo, [Asset]() { return FAssetData(Asset); }, Context);
}

void FUAFAnimNodeDataFactory::SpawnAssetRefusedNotification(const UObject* Asset)
{
	// A commandlet or an automation run without a UI has no notification area
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	FNotificationInfo Info(FText::Format(
		LOCTEXT("AssetRefused", "Cannot use '{0}' here, because the node it makes does not suit this slot."),
		FText::FromString(GetNameSafe(Asset))));
	Info.ExpireDuration = 8.0f;
	FSlateNotificationManager::Get().AddNotification(Info);
}

TInstancedStruct<FUAFAnimNodeDesc> FUAFAnimNodeDataFactory::CreateUAFAnimNodeDataFromObjectForSlot(UObject* Object, const FAssetFilterContext& Context)
{
	check(Object != nullptr);

	const FInitializerInfo* InitializerInfo = FindAssetInitializer(Object->GetClass());
	if (ensureMsgf(InitializerInfo != nullptr, TEXT("Unsupported object type (%s) passed to UAF::FAnimNodeFactory"), *Object->GetClass()->GetFullName()))
	{
		TInstancedStruct<FUAFAnimNodeDesc> Result = InitializerInfo->Initializer(Object, Context);

		// GetRegisteredObjectClasses filters on the declared type, so a result outside it would reach a slot
		// that asked for a narrower type. Refuse it, as a slot refuses any asset that does not suit it
		const UScriptStruct* ResultStruct = Result.GetScriptStruct();
		if (!ensureMsgf(ResultStruct == nullptr || ResultStruct->IsChildOf(InitializerInfo->AnimNodeDataType.Get()),
			TEXT("The initializer for %s made a %s, which does not derive from the declared %s"),
			*Object->GetClass()->GetName(), *ResultStruct->GetName(), *InitializerInfo->AnimNodeDataType->GetName()))
		{
			return TInstancedStruct<FUAFAnimNodeDesc>();
		}

		// The fixed type rule of IsAssetAllowed. Tested on the result, so it also holds for an initializer that
		// picks the type and does not check the slot itself
		if (!IsDescTypeAllowed(ResultStruct, Context))
		{
			return TInstancedStruct<FUAFAnimNodeDesc>();
		}

		return Result;
	}

	return TInstancedStruct<FUAFAnimNodeDesc>();
}

TInstancedStruct<FUAFAnimNodeDesc> FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectWithSettings(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc)
{
	return CreateUAFAnimNodeDescFromObjectForSlot(Asset, CurrentDesc, /*bAllowModifiers*/ true);
}

TInstancedStruct<FUAFAnimNodeDesc> FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(UObject* Asset, const TInstancedStruct<FUAFAnimNodeDesc>& CurrentDesc, bool bAllowModifiers)
{
	FAssetFilterContext Context;
	Context.bAllowModifiers = bAllowModifiers;

	TInstancedStruct<FUAFAnimNodeDesc> FromAsset = CreateUAFAnimNodeDataFromObjectForSlot(Asset, Context);

	const UScriptStruct* NewStruct = FromAsset.GetScriptStruct();

	// If the asset produces a different type (or there's no prior value), there's nothing to retain
	if (NewStruct == nullptr || !CurrentDesc.IsValid() || CurrentDesc.GetScriptStruct() != NewStruct)
	{
		return FromAsset;
	}

	// Copy over any non-default properties from Factory generated Desc to a copy of CurrentDesc
	TInstancedStruct<FUAFAnimNodeDesc> Result = CurrentDesc;
	TInstancedStruct<FUAFAnimNodeDesc> DefaultInstance;
	DefaultInstance.InitializeAsScriptStruct(NewStruct);

	uint8* ResultMemory = Result.GetMutableMemory();
	const uint8* AssetMemory = FromAsset.GetMemory();
	const uint8* DefaultMemory = DefaultInstance.GetMemory();

	for (TFieldIterator<FProperty> PropertyIt(NewStruct); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if (!Property->Identical_InContainer(AssetMemory, DefaultMemory))
		{
			Property->CopyCompleteValue_InContainer(ResultMemory, AssetMemory);
		}
	}

	// The copy takes a value from the asset only where that value differs from the default, so data that the
	// previous asset derived can survive it. The descriptor rebuilds that data from its new asset
	Result.GetMutable().PostAssetReplaced();

	return Result;
}

void FUAFAnimNodeDataFactory::UnregisterAsset(const FTopLevelAssetPath& InObjectClassPath)
{
	check(InObjectClassPath.IsValid());

	int Removed = AssetInitializers.Remove(InObjectClassPath);
	ensure(Removed > 0);
	Removed = AllSupportedObjectClassPaths.Remove(InObjectClassPath);
	ensure(Removed > 0);
}

UAFANIMNODEEDITOR_API bool FUAFAnimNodeDataFactory::IsAssetRegistered(const UClass* AssetClass)
{
	return FindAssetInitializer(AssetClass) != nullptr;
}

TArray<UClass*> FUAFAnimNodeDataFactory::GetRegisteredObjectClasses()
{
	TArray<UClass*> AllSupportedObjectClasses;
	AllSupportedObjectClasses.Reserve(AllSupportedObjectClassPaths.Num());
	for (const FTopLevelAssetPath& ClassName : AllSupportedObjectClassPaths)
	{
		if (UClass* Class = FindObject<UClass>(nullptr, ClassName.ToString()))
		{
			AllSupportedObjectClasses.Add(Class);
		}
	}
	return AllSupportedObjectClasses;
}

TArray<UClass*> FUAFAnimNodeDataFactory::GetRegisteredObjectClasses(TSubScriptStructOf<FUAFAnimNodeDesc> BaseAssetType)
{
	TArray<UClass*> CompatibleClasses;
	CompatibleClasses.Reserve(AllSupportedObjectClassPaths.Num());

	for (const TPair<FTopLevelAssetPath, FInitializerInfo>& Info : AssetInitializers)
	{
		if (Info.Value.AnimNodeDataType->IsChildOf(BaseAssetType.Get()))
		{
			if (UClass* Class = FindObject<UClass>(nullptr, Info.Key.ToString()))
			{
				CompatibleClasses.Add(Class);
			}
		}
	}

	return CompatibleClasses;
}
}

#undef LOCTEXT_NAMESPACE
