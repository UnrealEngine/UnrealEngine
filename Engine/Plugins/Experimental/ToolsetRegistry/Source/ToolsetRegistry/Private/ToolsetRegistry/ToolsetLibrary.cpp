// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetLibrary.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "UObject/UObjectIterator.h"
#include "Misc/AssertionMacros.h"
#include "UObject/PropertyAccessUtil.h"
#include "UnrealClient.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetJson.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetLibrary)

FString UToolsetLibrary::ListStructProperties(UStruct* Struct)
{
	if (!Struct)
	{
		return FString();
	}
	FString JsonProperties;
	TSharedPtr<FJsonObject> ClassSchema =
		UE::ToolsetRegistry::Internal::ToolsetJson::StructToJsonSchema(Struct, true);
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
	for (const auto& PropertyName : PropertyNames)
	{
		FProperty* Property = Object->GetClass()->FindPropertyByName(PropertyName);
		if(Property)
		{
			PropertyData->SetField(
				PropertyName.ToString(),
				UE::ToolsetRegistry::Internal::ToolsetJson::PropertyToJsonData(
					Property, Property->ContainerPtrToValuePtr<void>(Object)));
		}
	}
	return UE::ToolsetRegistry::Internal::JsonToString(PropertyData.ToSharedRef());
}

bool UToolsetLibrary::SetObjectProperties(UObject* Object, const FString& PropertiesJson)
{
	if (!Object)
	{
		return false;
	}

	bool AllPropertiesSet = false;
	TSharedPtr<FJsonObject> PropertyData =
		UE::ToolsetRegistry::Internal::JsonStringToJsonObject(PropertiesJson);
	if (PropertyData.IsValid())
	{
		AllPropertiesSet = true;
		const UClass* ObjectClass = Object->GetClass();
		for (const auto& Pair : PropertyData->Values)
		{
			const auto& Key = Pair.Key;
			FProperty* Property = ObjectClass->FindPropertyByName(FName(Key));
			if (Property)
			{
				TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = PropertyAccessUtil::BuildBasicChangeNotify(
					Property, Object, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
				PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
				void* SettingsPropPtr = Property->ContainerPtrToValuePtr<void>(Object);
				UE::ToolsetRegistry::Internal::ToolsetJson::JsonDataToProperty(
					PropertyData->TryGetField(Key), Property, SettingsPropPtr);
				PropertyAccessUtil::EmitPostChangeNotify(ChangeNotify.Get(), false);
			}
			else
			{
				AllPropertiesSet = false;
			}
		}
	}
	return AllPropertiesSet;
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
