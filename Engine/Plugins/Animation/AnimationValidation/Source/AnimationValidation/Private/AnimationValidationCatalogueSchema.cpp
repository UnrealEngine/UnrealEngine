// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationCatalogue.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "JsonSchema/JsonSchemaPropertyFilter.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UE::AnimationValidation::Catalogue::Private
{
	static const TCHAR* SchemaDraft = TEXT("https://json-schema.org/draft/2020-12/schema");
	// Store reflection data under a vendor key because JSON Schema has no matching fields.
	static const TCHAR* ExtensionKey = TEXT("x-ue");

	static TSharedPtr<FJsonValue> NormalizeExportedElements(const FProperty& ElementProperty, const TSharedPtr<FJsonValue>& Value);

	// The exporter writes empty references as "None"; convert them to JSON null, including nested defaults.
	static TSharedPtr<FJsonValue> NormalizeExportedValue(const FProperty& Property, const TSharedPtr<FJsonValue>& Value, const bool bIsFixedArrayElement = false)
	{
		if (!Value.IsValid())
		{
			return Value;
		}

		if (Property.ArrayDim > 1 && !bIsFixedArrayElement)
		{
			return NormalizeExportedElements(Property, Value);
		}

		FString StringValue;
		if (Property.IsA<FObjectPropertyBase>() && Value->TryGetString(StringValue) && StringValue == TEXT("None"))
		{
			return MakeShared<FJsonValueNull>();
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
		{
			return NormalizeExportedElements(*ArrayProperty->Inner, Value);
		}

		const FStructProperty* StructProperty = CastField<FStructProperty>(&Property);
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (StructProperty && StructProperty->Struct && Value->TryGetObject(Object))
		{
			for (const FProperty* MemberProperty : TFieldRange<FProperty>(StructProperty->Struct))
			{
				const FString MemberName = MemberProperty->GetAuthoredName();
				if ((*Object)->HasField(MemberName))
				{
					(*Object)->SetField(MemberName, NormalizeExportedValue(*MemberProperty, (*Object)->TryGetField(MemberName)));
				}
			}
		}

		return Value;
	}

	static TSharedPtr<FJsonValue> NormalizeExportedElements(const FProperty& ElementProperty, const TSharedPtr<FJsonValue>& Value)
	{
		const TArray<TSharedPtr<FJsonValue>>* Elements = nullptr;
		if (!Value->TryGetArray(Elements))
		{
			return Value;
		}

		TArray<TSharedPtr<FJsonValue>> Normalized;
		Normalized.Reserve(Elements->Num());
		for (const TSharedPtr<FJsonValue>& Element : *Elements)
		{
			Normalized.Add(NormalizeExportedValue(ElementProperty, Element, true));
		}

		return MakeShared<FJsonValueArray>(Normalized);
	}

	static TSharedPtr<FJsonValue> ExportDefaultValue(const FProperty& Property, const void* ContainerPtr)
	{
		// Start at the first fixed array element and keep authored names to match schema properties.
		const void* ValuePtr = Property.ContainerPtrToValuePtr<void>(ContainerPtr);
		const TSharedPtr<FJsonValue> Exported = FJsonObjectConverter::UPropertyToJsonValue(const_cast<FProperty*>(&Property), ValuePtr, 0, 0, nullptr, nullptr, EJsonObjectConversionFlags::SkipStandardizeCase);

		return NormalizeExportedValue(Property, Exported);
	}

	static FString DescribeCppType(const FProperty& Property)
	{
		FString ExtendedType;
		FString CppType = Property.GetCPPType(&ExtendedType);
		CppType += ExtendedType;
		if (Property.ArrayDim > 1)
		{
			CppType += FString::Printf(TEXT("[%d]"), Property.ArrayDim);
		}

		return CppType;
	}

	static const UClass* GetReferencedClass(const FProperty& Property)
	{
		const FProperty* ValueProperty = &Property;
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
		{
			ValueProperty = ArrayProperty->Inner;
		}

		const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(ValueProperty);
		return ObjectProperty ? ObjectProperty->PropertyClass : nullptr;
	}

	static void AddExtension(const TSharedRef<FJsonObject>& PropertySchema, const FProperty& Property)
	{
		const TSharedRef<FJsonObject> Extension = MakeShared<FJsonObject>();
		Extension->SetStringField(TEXT("cppType"), DescribeCppType(Property));
		if (const UStruct* OwnerStruct = Property.GetOwnerStruct())
		{
			Extension->SetStringField(TEXT("declaredIn"), OwnerStruct->GetName());
		}

		Extension->SetBoolField(TEXT("editable"), Property.HasAnyPropertyFlags(CPF_Edit) && !Property.HasAnyPropertyFlags(CPF_EditConst));
		if (Property.HasAllPropertyFlags(CPF_Edit | CPF_EditConst))
		{
			Extension->SetBoolField(TEXT("visibleOnly"), true);
		}
		if (Property.HasAnyPropertyFlags(CPF_EditorOnly))
		{
			Extension->SetBoolField(TEXT("editorOnly"), true);
		}
		if (Property.HasAnyPropertyFlags(CPF_Transient))
		{
			Extension->SetBoolField(TEXT("transient"), true);
		}
		if (Property.HasAnyPropertyFlags(CPF_PersistentInstance))
		{
			Extension->SetBoolField(TEXT("instanced"), true);
		}
		if (Property.HasAnyPropertyFlags(CPF_Config))
		{
			Extension->SetBoolField(TEXT("config"), true);
		}
		if (Property.HasAnyPropertyFlags(CPF_AssetRegistrySearchable))
		{
			Extension->SetBoolField(TEXT("assetRegistrySearchable"), true);
		}

		if (const UClass* ReferencedClass = GetReferencedClass(Property))
		{
			Extension->SetStringField(TEXT("objectClass"), ReferencedClass->GetPathName());
		}

		// Editor scripts cannot write a property that only permits edits to defaults.
		const bool bScriptReadable = Property.HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible | CPF_BlueprintAssignable);
		const bool bScriptWritable = bScriptReadable && !Property.HasAnyPropertyFlags(PropertyAccessUtil::EditorReadOnlyFlags | CPF_DisableEditOnInstance);
		Extension->SetStringField(TEXT("scriptAccess"), bScriptWritable ? TEXT("read-write") : (bScriptReadable ? TEXT("read-only") : TEXT("none")));

#if WITH_EDITORONLY_DATA
		static const FName MetaKeys[] =
		{
			FName("Category"),
			FName("DisplayName"),
			FName("EditCondition"),
			FName("EditConditionHides"),
			FName("InlineEditConditionToggle"),
			FName("UIMin"),
			FName("UIMax"),
			FName("Units"),
			FName("NoResetToDefault"),
		};

		const TSharedRef<FJsonObject> Meta = MakeShared<FJsonObject>();
		for (const FName& Key : MetaKeys)
		{
			if (Property.HasMetaData(Key))
			{
				const FString& Value = Property.GetMetaData(Key);
				if (Value.IsEmpty())
				{
					Meta->SetBoolField(Key.ToString(), true);
				}
				else
				{
					Meta->SetStringField(Key.ToString(), Value);
				}
			}
		}

		if (Meta->Values.Num() > 0)
		{
			Extension->SetObjectField(TEXT("meta"), Meta);
		}
#endif // WITH_EDITORONLY_DATA

		PropertySchema->SetObjectField(ExtensionKey, Extension);
	}

	static TSharedPtr<FJsonObject> GetItemsSchema(const TSharedRef<FJsonObject>& ArraySchema)
	{
		const TSharedPtr<FJsonObject>* ItemsSchema = nullptr;
		return ArraySchema->TryGetObjectField(TEXT("items"), ItemsSchema) ? *ItemsSchema : nullptr;
	}

	static void EnrichObjectSchema(const TSharedRef<FJsonObject>& ObjectSchema, const UStruct& Struct, const void* DefaultsPtr);

	// An object reference written as a path is null when empty (NormalizeExportedValue), so its type admits both
	static void AllowNullObjectReference(const FProperty& Property, const TSharedRef<FJsonObject>& PropertySchema)
	{
		const FProperty* ValueProperty = &Property;
		TSharedPtr<FJsonObject> ValueSchema = PropertySchema;
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
		{
			ValueProperty = ArrayProperty->Inner;
			ValueSchema = GetItemsSchema(PropertySchema);
		}
		else if (Property.ArrayDim > 1)
		{
			ValueSchema = GetItemsSchema(PropertySchema);
		}

		FString Type;
		if (ValueSchema.IsValid() && ValueProperty->IsA<FObjectPropertyBase>() && ValueSchema->TryGetStringField(TEXT("type"), Type) && Type == TEXT("string"))
		{
			ValueSchema->SetArrayField(TEXT("type"), { MakeShared<FJsonValueString>(TEXT("string")), MakeShared<FJsonValueString>(TEXT("null")) });
		}
	}

	static void EnrichPropertySchema(const TSharedRef<FJsonObject>& PropertySchema, const FProperty& Property, const void* ContainerPtr)
	{
		// Read the default container because generated schemas omit defaults and change member name case.
		if (ContainerPtr)
		{
			if (TSharedPtr<FJsonValue> DefaultValue = ExportDefaultValue(Property, ContainerPtr))
			{
				PropertySchema->SetField(TEXT("default"), DefaultValue);
			}
		}

		// Remove "required" because serialized assets contain every property.
		PropertySchema->RemoveField(TEXT("required"));
		if (const TSharedPtr<FJsonObject> ItemsSchema = GetItemsSchema(PropertySchema))
		{
			ItemsSchema->RemoveField(TEXT("required"));
		}

		if (Property.HasAnyPropertyFlags(CPF_Deprecated))
		{
			PropertySchema->SetBoolField(TEXT("deprecated"), true);
		}

		AddExtension(PropertySchema, Property);
		AllowNullObjectReference(Property, PropertySchema);

		const void* ValuePtr = ContainerPtr ? Property.ContainerPtrToValuePtr<void>(ContainerPtr) : nullptr;
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
		{
			// Use the first struct element for defaults in a fixed array.
			const TSharedPtr<FJsonObject> ElementSchema = Property.ArrayDim > 1 ? GetItemsSchema(PropertySchema) : PropertySchema;
			if (ElementSchema.IsValid() && StructProperty->Struct)
			{
				EnrichObjectSchema(ElementSchema.ToSharedRef(), *StructProperty->Struct, ValuePtr);
			}
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&Property))
		{
			const FStructProperty* InnerStructProperty = CastField<FStructProperty>(ArrayProperty->Inner);
			const TSharedPtr<FJsonObject> ItemsSchema = GetItemsSchema(PropertySchema);
			if (InnerStructProperty && InnerStructProperty->Struct && ItemsSchema.IsValid())
			{
				// Use a new struct because the default dynamic array has no element.
				const FStructOnScope DefaultElement(InnerStructProperty->Struct);
				EnrichObjectSchema(ItemsSchema.ToSharedRef(), *InnerStructProperty->Struct, DefaultElement.GetStructMemory());
			}
		}
	}

	static void EnrichObjectSchema(const TSharedRef<FJsonObject>& ObjectSchema, const UStruct& Struct, const void* DefaultsPtr)
	{
		const TSharedPtr<FJsonObject>* PropertiesSchema = nullptr;
		if (!ObjectSchema->TryGetObjectField(TEXT("properties"), PropertiesSchema))
		{
			return;
		}

		for (const FProperty* Property : TFieldRange<FProperty>(&Struct))
		{
			const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
			if ((*PropertiesSchema)->TryGetObjectField(Property->GetAuthoredName(), PropertySchema))
			{
				EnrichPropertySchema(PropertySchema->ToSharedRef(), *Property, DefaultsPtr);
			}
		}
	}

	static TSharedRef<FJsonObject> WithSchemaPreamble(const TSharedRef<FJsonObject>& GeneratedSchema, const FString& Id)
	{
		const TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("$schema"), SchemaDraft);
		Schema->SetStringField(TEXT("$id"), Id);
		for (const TTuple<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Field : GeneratedSchema->Values)
		{
			Schema->SetField(FString(Field.Key), Field.Value);
		}

		return Schema;
	}

	/** The script-exposed functions the class declares itself, by name, each with its signature and the flags that decide how a script sees it. */
	static TSharedRef<FJsonObject> GenerateExposedFunctions(const UClass& AssetClass)
	{
		TArray<const UFunction*> Functions;
		for (TFieldIterator<UFunction> It(&AssetClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			if (It->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure | FUNC_BlueprintEvent))
			{
				Functions.Add(*It);
			}
		}
		Functions.Sort([](const UFunction& Left, const UFunction& Right) { return Left.GetName() < Right.GetName(); });

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		for (const UFunction* Function : Functions)
		{
			FString ReturnType = TEXT("void");
			TArray<FString> Parameters;
			for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_ReturnParm))
				{
					ReturnType = DescribeCppType(**It);
				}
				else
				{
					// GetCPPType carries no constness or reference; the parameter flags do
					const bool bIsConst = It->HasAnyPropertyFlags(CPF_ConstParm);
					const bool bIsReference = It->HasAnyPropertyFlags(CPF_OutParm | CPF_ReferenceParm);
					Parameters.Add(FString::Printf(TEXT("%s%s%s %s"), bIsConst ? TEXT("const ") : TEXT(""), *DescribeCppType(**It), bIsReference ? TEXT("&") : TEXT(""), *It->GetName()));
				}
			}

			TArray<TSharedPtr<FJsonValue>> Flags;
			const auto AddFlag = [Function, &Flags](const EFunctionFlags Flag, const TCHAR* Name)
			{
				if (Function->HasAnyFunctionFlags(Flag))
				{
					Flags.Add(MakeShared<FJsonValueString>(Name));
				}
			};
			AddFlag(FUNC_BlueprintCallable, TEXT("BlueprintCallable"));
			AddFlag(FUNC_BlueprintPure, TEXT("BlueprintPure"));
			AddFlag(FUNC_BlueprintEvent, TEXT("BlueprintEvent"));
			AddFlag(FUNC_Static, TEXT("Static"));
			AddFlag(FUNC_Const, TEXT("Const"));

			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("signature"), FString::Printf(TEXT("%s %s(%s)"), *ReturnType, *Function->GetName(), *FString::Join(Parameters, TEXT(", "))));
			Entry->SetArrayField(TEXT("flags"), Flags);
			Result->SetObjectField(Function->GetName(), Entry);
		}

		return Result;
	}

	static TSharedRef<FJsonObject> GenerateAssetSchema(const UClass& AssetClass, const bool bAppliesToSubclasses)
	{
		// Preserve authored names so the schema matches the asset properties.
		FJsonSchemaPropertyFilter Filter;
		Filter.ConversionFlags = EJsonObjectConversionFlags::SkipStandardizeCase;

		const TSharedPtr<FJsonObject> Generated = FJsonSchemaGenerator::UStructToJsonSchemaObject(&AssetClass, Filter);
		const TSharedRef<FJsonObject> Schema = WithSchemaPreamble(Generated.ToSharedRef(), FString::Printf(TEXT("urn:unreal:animation-validation:%s"), *AssetClass.GetName()));

		const TSharedRef<FJsonObject> Extension = MakeShared<FJsonObject>();
		Extension->SetStringField(TEXT("class"), AssetClass.GetPathName());
		Extension->SetBoolField(TEXT("appliesToSubclasses"), bAppliesToSubclasses);
		if (bAppliesToSubclasses)
		{
			// Store each concrete subclass and its parent so tools can resolve rule scope without reflection.
			TArray<TSharedPtr<FJsonValue>> Subclasses;
			const TSharedRef<FJsonObject> Hierarchy = MakeShared<FJsonObject>();
			for (const UClass* Class : FindConcreteClasses(AssetClass))
			{
				if (Class != &AssetClass)
				{
					Subclasses.Add(MakeShared<FJsonValueString>(Class->GetPathName()));
					Hierarchy->SetStringField(Class->GetPathName(), Class->GetSuperClass() ? Class->GetSuperClass()->GetPathName() : FString());
				}
			}
			Extension->SetArrayField(TEXT("subclasses"), Subclasses);
			Extension->SetObjectField(TEXT("hierarchy"), Hierarchy);
		}
		Extension->SetObjectField(TEXT("functions"), GenerateExposedFunctions(AssetClass));
		Schema->SetObjectField(ExtensionKey, Extension);

		EnrichObjectSchema(Schema, AssetClass, AssetClass.GetDefaultObject());
		Schema->RemoveField(TEXT("required"));

		return Schema;
	}

	static FString ToPrettyJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Output;
		const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Output);
		FJsonSerializer::Serialize(Object, Writer);

		return Output;
	}
}

FString UE::AnimationValidation::Catalogue::GetCatalogueDirectory()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AnimationValidation"));
	checkf(Plugin.IsValid(), TEXT("The AnimationValidation module runs from its own plugin"));
	return FPaths::Combine(Plugin->GetBaseDir(), TEXT("Docs"), TEXT("Catalogue"));
}

FString UE::AnimationValidation::Catalogue::GeneratePropertySchemaJson(const FCompiledCatalogue& Catalogue)
{
	const UClass* AssetClass = Catalogue.GetAssetClass();
	return AssetClass ? Private::ToPrettyJson(Private::GenerateAssetSchema(*AssetClass, Catalogue.Catalogue.bAppliesToSubclasses)) : FString();
}
