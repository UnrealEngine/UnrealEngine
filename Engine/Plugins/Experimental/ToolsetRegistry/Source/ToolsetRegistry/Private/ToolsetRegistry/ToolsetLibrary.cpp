// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetLibrary.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "UObject/UObjectIterator.h"
#include "Misc/AssertionMacros.h"
#include "UObject/PropertyAccessUtil.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UnrealClient.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetJson.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetLibrary)

FString UToolsetLibrary::ListStructProperties(UStruct* Struct, bool bUserVisiblePropertiesOnly)
{
	if (!Struct)
	{
		return FString();
	}
	FString JsonProperties;
	TSharedPtr<FJsonObject> ClassSchema =
		UE::ToolsetRegistry::Internal::ToolsetJson::StructToJsonSchema(Struct, bUserVisiblePropertiesOnly);
	const TSharedPtr<FJsonObject>* ClassProperties = nullptr;
	if (ClassSchema->TryGetObjectField(TEXT("properties"), ClassProperties))
	{
		check(ClassProperties);
		JsonProperties = UE::ToolsetRegistry::Internal::JsonToString(
			ClassProperties->ToSharedRef());
	}
	return JsonProperties;
}

FString UToolsetLibrary::GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames)
{
	check(Object);
	TSharedPtr<FJsonObject> PropertyData = MakeShared<FJsonObject>();
	TArray<FString> InaccessibleProperties;
	for (const auto& PropertyName : PropertyNames)
	{
		FProperty* Property = PropertyAccessUtil::FindPropertyByName(PropertyName, Object->GetClass());
		if (!Property)
		{
			InaccessibleProperties.Add(PropertyName.ToString());
			continue;
		}
		const EPropertyAccessResultFlags AccessResult = PropertyAccessUtil::CanGetPropertyValue(Property);
		if (EnumHasAnyFlags(AccessResult, EPropertyAccessResultFlags::PermissionDenied))
		{
			InaccessibleProperties.Add(PropertyName.ToString());
			continue;
		}
		PropertyData->SetField(
			PropertyName.ToString(),
			UE::ToolsetRegistry::Internal::ToolsetJson::PropertyToJsonData(
				Property, Property->ContainerPtrToValuePtr<void>(Object)));
	}
	if (!InaccessibleProperties.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetObjectProperties on '%s' (%s): the following properties could not be read: %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(),
			*FString::Join(InaccessibleProperties, TEXT(", "))));
	}
	return UE::ToolsetRegistry::Internal::JsonToString(PropertyData.ToSharedRef());
}

bool UToolsetLibrary::SetObjectProperties(UObject* Object, const FString& PropertiesJson)
{
	if (!Object)
	{
		return false;
	}

	TSharedPtr<FJsonObject> PropertyData =
		UE::ToolsetRegistry::Internal::JsonStringToJsonObject(PropertiesJson);
	if (!PropertyData.IsValid())
	{
		return false;
	}

	const UClass* ObjectClass = Object->GetClass();
	const bool bObjectIsTemplate = PropertyAccessUtil::IsObjectTemplate(Object);
	TArray<FString> InaccessibleProperties;
	for (const auto& Pair : PropertyData->Values)
	{
		const auto& Key = Pair.Key;
		FProperty* Property = PropertyAccessUtil::FindPropertyByName(FName(Key), ObjectClass);
		if (!Property)
		{
			InaccessibleProperties.Add(*Key);
			continue;
		}
		const EPropertyAccessResultFlags AccessResult = PropertyAccessUtil::CanSetPropertyValue(
			Property, PropertyAccessUtil::EditorReadOnlyFlags, bObjectIsTemplate);
		if (EnumHasAnyFlags(AccessResult, EPropertyAccessResultFlags::PermissionDenied))
		{
			InaccessibleProperties.Add(*Key);
			continue;
		}
		TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = PropertyAccessUtil::BuildBasicChangeNotify(
			Property, Object, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
		PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
		void* SettingsPropPtr = Property->ContainerPtrToValuePtr<void>(Object);
		UE::ToolsetRegistry::Internal::ToolsetJson::JsonDataToProperty(
			PropertyData->TryGetField(Key), Property, SettingsPropPtr);
		PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
	}
	if (!InaccessibleProperties.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("SetObjectProperties on '%s' (%s): the following properties could not be set: %s"),
			*Object->GetPathName(), *Object->GetClass()->GetName(),
			*FString::Join(InaccessibleProperties, TEXT(", "))));
		return false;
	}
	return true;
}

TArray<UClass*> UToolsetLibrary::GetDerivedClasses(UClass* BaseClass)
{
	check(BaseClass);

	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TSet<FTopLevelAssetPath> DerivedNames;
	AssetRegistry.GetDerivedClassNames({ BaseClass->GetClassPathName() }, {}, DerivedNames);

	TArray<UClass*> DerivedClasses;
	for (const FTopLevelAssetPath& DerivedName : DerivedNames)
	{
		// We ignore skeleton classes (contained in BPs) but consider all other subclasses.
		if (!DerivedName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")))
		{
			FString PathName = DerivedName.ToString();
			UClass* LoadedClass = FSoftClassPath(PathName).TryLoadClass<UObject>();
			if (LoadedClass)
			{
				DerivedClasses.Add(LoadedClass);
			}
			else
			{
				UE_LOG(LogToolsetRegistry, Warning,
					TEXT("Unable to load subclass: %s"), *DerivedName.ToString());
			}
		}
	}
	return DerivedClasses;
}

TArray<UScriptStruct*> UToolsetLibrary::GetDerivedStructs(UScriptStruct* BaseStruct)
{
	check(BaseStruct);

	TArray<UScriptStruct*> DerivedStructs;
	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		UScriptStruct* Struct = *It;
		if (Struct != BaseStruct && Struct->IsChildOf(BaseStruct))
		{
			DerivedStructs.Add(Struct);
		}
	}
	return DerivedStructs;
}

FString UToolsetLibraryTemp::ScreenshotPath(const FString& Filename)
{
	FString FullPath = Filename;
	FScreenshotRequest::CreateViewportScreenShotFilename(FullPath);
	return FullPath;
}

FToolsetImage UToolsetLibraryTemp::ScreenshotToImage(const FString& FullPath)
{	
	FToolsetImage Image;
	Image.SetFromFile(FullPath);
	return Image;
}
