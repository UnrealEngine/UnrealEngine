// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetLibrary.h"

#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "LevelEditorViewport.h"
#include "UObject/PropertyAccessUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetLibrary)

FString UToolsetLibraryTemp::ListClassProperties(UClass* Class)
{
	FString JsonProperties;
	FJsonSchemaPropertyFilter Filter;
	Filter.CheckFlags |= CPF_BlueprintVisible;
	Filter.SkipFlags |= CPF_Deprecated;
	TSharedPtr<FJsonObject> ClassSchema = FJsonSchemaGenerator::UStructToJsonSchemaObject(Class, Filter);
	const TSharedPtr<FJsonObject>* ClassProperties = nullptr;
	if (ClassSchema->TryGetObjectField(TEXT("properties"), ClassProperties))
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonProperties);
		FJsonSerializer::Serialize(ClassProperties->ToSharedRef(), Writer);
	}
	return JsonProperties;
}

FString UToolsetLibraryTemp::GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames)
{
	check(Object);
	TSharedPtr<FJsonObject> PropertyData = MakeShared<FJsonObject>();
	for (const auto& PropertyName : PropertyNames)
	{
		FProperty* Property = Object->GetClass()->FindPropertyByName(PropertyName);
		if(Property)
		{			
			PropertyData->SetField(PropertyName.ToString(), FJsonObjectConverter::UPropertyToJsonValue(Property, Property->ContainerPtrToValuePtr<void>(Object)));
		}
	}
	FString JsonProperties;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonProperties);
	FJsonSerializer::Serialize(PropertyData.ToSharedRef(), Writer);
	return JsonProperties;
}

bool UToolsetLibraryTemp::SetObjectProperties(UObject* Object, const FString& PropertiesJson)
{
	bool AllPropertiesSet = false;
	TSharedPtr<FJsonObject> PropertyData;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(PropertiesJson);
	if (FJsonSerializer::Deserialize(Reader, PropertyData) && PropertyData.IsValid())
	{
		AllPropertiesSet = true;
		const UClass* ObjectClass = Object->GetClass();
		TSet<FString> Keys;
		PropertyData->Values.GetKeys(Keys);
		for (const auto& Key : Keys)
		{
			FProperty* Property = ObjectClass->FindPropertyByName(FName(Key));
			if (Property)
			{
				TUniquePtr<FPropertyAccessChangeNotify> ChangeNotify = PropertyAccessUtil::BuildBasicChangeNotify(Property, Object, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
				PropertyAccessUtil::EmitPreChangeNotify(ChangeNotify.Get(), false);
				void* SettingsPropPtr = Property->ContainerPtrToValuePtr<void>(Object);
				FJsonObjectConverter::JsonValueToUProperty(PropertyData->TryGetField(Key), Property, SettingsPropPtr);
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
