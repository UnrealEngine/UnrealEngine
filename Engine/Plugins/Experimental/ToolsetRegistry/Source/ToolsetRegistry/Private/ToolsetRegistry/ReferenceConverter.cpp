// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReferenceConverter.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#if WITH_EDITOR
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "Engine/Blueprint.h"
#endif
#include "JsonObjectConverter.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Misc/PackageName.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/Class.h"

#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/PropertyAccessors.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/RaiseScriptError.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

namespace
{
	bool StringMeansNull(const FString& String)
	{
		return String.IsEmpty() || String.Equals("None", ESearchCase::IgnoreCase) || String.Equals("null", ESearchCase::IgnoreCase);
	}

	// Property may itself be the FOptionalProperty, or the transient inner value property it
	// wraps (see GetPropertyDisplayName); check both for the owning param.
	bool IsRequiredNonNullableParam(const FProperty* Property)
	{
		const FOptionalProperty* OptionalProperty = CastField<const FOptionalProperty>(Property);
		if (!OptionalProperty)
		{
			OptionalProperty = CastField<const FOptionalProperty>(Property->Owner.ToField());
		}
		if (OptionalProperty)
		{
			return false;
		}
		const UFunction* OwningFunction = Cast<UFunction>(Property->Owner.ToUObject());
		return OwningFunction && !UE::ToolsetRegistry::IsBakedParamNullable(OwningFunction, Property->GetFName());
	}

	// Returns true iff Property is owned by a UFunction and isn't Optional-wrapped. Approximates
	// IsRequiredNonNullableParam() without its IsBakedParamNullable() lookup, which asserts when
	// called during schema generation (the toolset's manifest entry isn't stored yet at that point).
	bool IsPlainRequiredFunctionParam(const FProperty* Property)
	{
		if (CastField<const FOptionalProperty>(Property) ||
			CastField<const FOptionalProperty>(Property->Owner.ToField()))
		{
			return false;
		}
		return Cast<UFunction>(Property->Owner.ToUObject()) != nullptr;
	}

	// Returns the display name for a property in error messages.
	// Python optional params (e.g. 'unreal.Class | None') are implemented as an FOptionalProperty
	// wrapping an inner transient value property named 'TransientPythonProperty'. In that case,
	// return the outer optional property's name (the actual parameter name) instead.
	FString GetPropertyDisplayName(const FProperty* Property)
	{
		if (const FField* OwnerField = Property->Owner.ToField())
		{
			if (CastField<const FOptionalProperty>(OwnerField))
			{
				return OwnerField->GetName();
			}
		}
		return Property->GetName();
	}

	// Raises a script error with the given message and returns false, so each rejection site
	// in JsonDataToProperty collapses to `return RejectWith(FString::Printf(...));` instead of
	// a three-line RaiseScriptError + return pair. Takes a pre-built FString because
	// FString::Printf's format-string parameter must be a literal; forwarding it through a
	// template won't compile.
	bool RejectWith(const FString& Message)
	{
		UE::ToolsetRegistry::RaiseScriptError(Message);
		return false;
	}

	// Rejects a path that resolved to a destroyed object, reported apart from a bad path so the caller
	// re-queries rather than looking for a typo.
	bool RejectDestroyed(const FString& RefPath, const FProperty* Property)
	{
		return RejectWith(FString::Printf(
			TEXT("%s has been destroyed and cannot be used for property '%s'; query for a current ")
			TEXT("object instead of reusing this path."),
			*RefPath, *GetPropertyDisplayName(Property)));
	}

	// Helper to validate soft reference type without loading the asset
	bool ValidateSoftReferenceType(
		const FString& RefPath,
		const UClass* ExpectedClass,
		FString& OutErrorMessage)
	{
		// Try to get asset data from registry
		FAssetRegistryModule& AssetRegistryModule =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		FSoftObjectPath SoftPath(RefPath);
		FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(SoftPath);

		if (!AssetData.IsValid())
		{
			// Asset not in registry - could be:
			// 1. Invalid path (asset doesn't exist)
			// 2. Not scanned yet
			// 3. Generated at runtime
			// We'll allow it and let it fail at load time if invalid
			return true; // Permissive: don't block unknown assets
		}

		// Get the asset's class
		UClass* AssetClass = AssetData.GetClass();
		if (!AssetClass)
		{
			// Can't determine class from registry
			return true; // Permissive
		}

		// Check if asset class is compatible with expected class
		if (!AssetClass->IsChildOf(ExpectedClass))
		{
			OutErrorMessage = FString::Printf(
				TEXT("%s is not valid %s (asset is %s) for property"),
				*RefPath,
				*ExpectedClass->GetName(),
				*AssetClass->GetName());
			return false;
		}

		return true;
	}

	// Asks the same global Class Viewer filter the editor's class pickers consult (see
	// UToolsetLibrary::IsClassAllowed, which this mirrors - ReferenceConverter can't call it
	// directly, as ToolsetRegistry can't depend on ToolsetRegistryEditor). Permissive when no
	// filter is registered.
	bool IsClassAllowedByClassViewer(const UClass* Class)
	{
#if WITH_EDITOR
		if (!IsValid(Class))
		{
			return false;
		}
		FClassViewerModule* ClassViewerModule = FModuleManager::GetModulePtr<FClassViewerModule>("ClassViewer");
		if (!ClassViewerModule)
		{
			return true;
		}
		const TSharedPtr<IClassViewerFilter>& GlobalFilter = ClassViewerModule->GetGlobalClassViewerFilter();
		if (!GlobalFilter.IsValid())
		{
			return true;
		}
		return GlobalFilter->IsClassAllowed(
			FClassViewerInitializationOptions(), Class, ClassViewerModule->CreateFilterFuncs());
#else
		return true;
#endif
	}

	// Checks the project's asset-reference policy for Outer referencing ReferencedObject (or
	// RefPath, if unresolved). Permissive when we can't tell either way; a later validation pass
	// catches real violations.
	bool CheckAssetReferenceFilter(
		const UObject* Outer, const FString& RefPath, const FProperty* Property,
		const UObject* ReferencedObject = nullptr)
	{
#if WITH_EDITOR
		if (!Outer || !GEditor)
		{
			return true;
		}

		FAssetData ReferencedAssetData;
		if (ReferencedObject)
		{
			// Handles a Blueprint generated class by substituting the owning UBlueprint automatically.
			ReferencedAssetData = FAssetData(ReferencedObject);
		}
		else
		{
			// Cheap, no forced load: use it if already resolvable in memory.
			UObject* Resolved = FSoftObjectPath(RefPath).ResolveObject();
			if (Resolved)
			{
				ReferencedAssetData = FAssetData(Resolved);
			}
			else
			{
				FAssetRegistryModule& AssetRegistryModule =
					FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
				IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

				ReferencedAssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(RefPath));
				if (!ReferencedAssetData.IsValid())
				{
					// Package-name fallback, trusted only when unambiguous (exactly one candidate) -
					// GetAssetsByPackageName's order isn't guaranteed otherwise.
					TArray<FAssetData> ReferencedCandidates;
					AssetRegistry.GetAssetsByPackageName(
						FName(*FPackageName::ObjectPathToPackageName(RefPath)), ReferencedCandidates);
					if (ReferencedCandidates.Num() == 1)
					{
						ReferencedAssetData = ReferencedCandidates[0];
					}
				}
			}
		}
		if (!ReferencedAssetData.IsValid())
		{
			return true;
		}

		FAssetReferenceFilterContext FilterContext;
		FilterContext.AddReferencingAsset(FAssetData(Outer));
		TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(FilterContext);
		if (!Filter.IsValid() || Filter->PassesFilter(ReferencedAssetData))
		{
			return true;
		}

		return RejectWith(FString::Printf(
			TEXT("%s is not allowed to be referenced by property '%s': refused by the project's asset ")
			TEXT("reference policy"),
			*RefPath, *GetPropertyDisplayName(Property)));
#else
		return true;
#endif
	}
}

namespace UE::ToolsetRegistry
{
	FString FToolsetReferenceConverter::GetName() const
	{
		static FString Name(TEXT("ReferenceConverter"));
		return Name;
	}

	bool FToolsetReferenceConverter::CanConvertProperty(TNotNull<const FProperty*> Property)
	{
		if (CastField<FObjectProperty>(Property))
		{
			return true;
		}
		else if (
			CastField<FSoftObjectProperty>(Property) ||
			CastField<FWeakObjectProperty>(Property))
		{
			return true;
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const UScriptStruct* ScriptStruct = StructProperty->Struct;
			if (ScriptStruct == FSoftObjectPath::StaticStruct() ||
				ScriptStruct == FSoftClassPath::StaticStruct())
			{
				return true;
			}
		}

		return false;
	}

	TSharedPtr<FJsonObject> FToolsetReferenceConverter::PropertyToJsonSchema(
		TNotNull<const FProperty*> Property)
	{
		TSharedPtr<FJsonObject> Schema = MakeShared< FJsonObject>();
		FJsonObject::Duplicate(
			FJsonSchemaGenerator::UStructToJsonSchemaObject<FToolsetReference>(), Schema);
		UClass* ClassType = nullptr;
		bool IsClass = false;
		if (const FClassProperty* ClassProperty = CastField<FClassProperty>(Property))
		{
			ClassType = ClassProperty->MetaClass;
			IsClass = true;
		}
		else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			ClassType = ObjectProperty->PropertyClass;
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const UScriptStruct* ScriptStruct = StructProperty->Struct;
			if (ScriptStruct == FSoftObjectPath::StaticStruct())
			{
				ClassType = UObject::StaticClass();
			}
			else if (ScriptStruct == FSoftClassPath::StaticStruct())
			{
				ClassType = UObject::StaticClass();
				IsClass = true;
			}
		}
		else
		{
			check(false);
		}
		check(ClassType);
		FString TypeInfo = IsClass ? FString(TEXT("Class@")) : FString();
		TypeInfo += ClassType->GetPathName();
		Schema->SetStringField(TEXT("title"), TypeInfo);

		// The Duplicate above carried FToolsetReference's own struct tooltip in as "description",
		// which in a property's slot shadows what that property documents about itself. Drop it and
		// let the generator merge the property's own description in; "title" still names the type.
		Schema->RemoveField(TEXT("description"));

		// Drop the misleading empty-string default; mirror JsonDataToProperty()'s tolerance for an
		// omitted refPath (instanced edit-in-place, non-function members, Optional params).
		const bool bRefPathRequired =
			!Property->HasAnyPropertyFlags(CPF_PersistentInstance) && IsPlainRequiredFunctionParam(Property);
		if (const TSharedPtr<FJsonObject>* PropertiesField;
			Schema->TryGetObjectField(TEXT("properties"), PropertiesField))
		{
			if (const TSharedPtr<FJsonObject>* RefPathField;
				(*PropertiesField)->TryGetObjectField(TEXT("refPath"), RefPathField))
			{
				(*RefPathField)->RemoveField(TEXT("default"));
			}
			if (bRefPathRequired)
			{
				TArray<TSharedPtr<FJsonValue>> Required;
				Required.Add(MakeShared<FJsonValueString>(TEXT("refPath")));
				Schema->SetArrayField(TEXT("required"), Required);
			}
		}

		return Schema;
	}

	TSharedPtr<FJsonValue> FToolsetReferenceConverter::PropertyToDefault(
		TNotNull<const FProperty*> Property, const FString& DefaultString)
	{
		if (StringMeansNull(DefaultString))
		{
			return MakeShared<FJsonValueNull>();
		}
		else
		{
			FToolsetReference Reference;
			Reference.RefPath = DefaultString;
			TSharedPtr<FJsonObject> DefaultObject = MakeShared<FJsonObject>();
			DefaultObject = FJsonObjectConverter::UStructToJsonObject(Reference);
			return MakeShared<FJsonValueObject>(DefaultObject);
		}
	}

	TSharedPtr<FJsonValue> FToolsetReferenceConverter::PropertyToJsonData(
		TNotNull<FProperty*> Property, const void* Value)
	{
		FToolsetReference Reference;
		if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
		{
			// A soft reference keeps its target path whether or not the asset is loaded.
			// Read the path straight from the FSoftObjectPtr instead of routing through
			// PropertyValueAsObject, whose GetObjectPropertyValue returns null for an
			// unloaded target. That null would collapse the reference to JSON null and
			// drop the path. Also covers FSoftClassProperty, which derives from this type.
			const FSoftObjectPtr* SoftObjectPtr = static_cast<const FSoftObjectPtr*>(Value);
			if (SoftObjectPtr->IsNull())
			{
				return MakeShared<FJsonValueNull>();
			}
			Reference.RefPath = SoftObjectPtr->ToString();
		}
		else if (auto MaybeObject = Internal::PropertyValueAsObject<UObject>(Property, Value);
			MaybeObject.IsSet())
		{
			if (*MaybeObject)
			{
				Reference.RefPath = (*MaybeObject)->GetPathName();
			}
			else
			{
				// Emit explicit JSON null so the engine's
				// FJsonObjectConverter does not interpret nullptr as
				// "callback didn't handle this property" and fall back to
				// FObjectProperty::ExportTextItem, which would produce the
				// literal string "None" for null UObject references.
				return MakeShared<FJsonValueNull>();
			}
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const UScriptStruct* ScriptStruct = StructProperty->Struct;
			if (ScriptStruct == FSoftObjectPath::StaticStruct())
			{
				const FSoftObjectPath* SoftObjectPath = static_cast<const FSoftObjectPath*>(Value);
				Reference.RefPath = SoftObjectPath->ToString();
			}
			else if (ScriptStruct == FSoftClassPath::StaticStruct())
			{
				const FSoftClassPath* SoftClassPath = static_cast<const FSoftClassPath*>(Value);
				Reference.RefPath = SoftClassPath->ToString();
			}
			else
			{
				check(false);
			}
		}
		else
		{
			check(false);
		}
		return MakeShared<FJsonValueObject>(FJsonObjectConverter::UStructToJsonObject(Reference));
	}

	bool FToolsetReferenceConverter::JsonDataToProperty(
		const TSharedPtr<FJsonValue>& JsonValue, TNotNull<FProperty*> Property,
		void* OutValue, const FToolsetJsonImportContext& Context)
	{
		FString RefPath;
		if (JsonValue->Type == EJson::Object)
		{
			JsonValue->AsObject()->TryGetStringField(TEXT("refPath"), RefPath);
		}
		else if (JsonValue->Type == EJson::String)
		{
			RefPath = JsonValue->AsString();
		}

		bool IsNull = false;
		if (JsonValue->Type == EJson::Null || StringMeansNull(RefPath))
		{
			RefPath = "None";
			IsNull = true;
		}

		check(!RefPath.IsEmpty());

		if (IsNull)
		{
			// refPath's presence, not just its value, carries meaning here: absent means edit
			// what's already there, present-and-null-ish means clear.
			if (const FObjectProperty* InstancedProperty = CastField<const FObjectProperty>(Property);
				InstancedProperty && InstancedProperty->HasAnyPropertyFlags(CPF_PersistentInstance) &&
				JsonValue->Type == EJson::Object)
			{
				const TSharedPtr<FJsonObject> JsonObject = JsonValue->AsObject();
				const bool bHasConfigFields =
					JsonObject->Values.Num() > (JsonObject->HasField(TEXT("refPath")) ? 1 : 0);
				if (bHasConfigFields)
				{
					if (JsonObject->HasField(TEXT("refPath")))
					{
						return RejectWith(FString::Printf(
							TEXT("instanced property '%s' has a null-ish \"refPath\" (clearing it) ")
							TEXT("alongside other fields to configure it, which is contradictory. Omit ")
							TEXT("\"refPath\" entirely to edit the existing instance in place, or give a ")
							TEXT("non-null \"refPath\" naming the class to create."),
							*GetPropertyDisplayName(Property)));
					}

					if (UObject* Existing = InstancedProperty->GetObjectPropertyValue(OutValue))
					{
						// Patching an already-referenced object needs no Outer, unlike attaching
						// or constructing one.
						if (Context.Outer && !Existing->IsIn(Context.Outer))
						{
							return RejectWith(FString::Printf(
								TEXT("instanced property '%s' currently references %s, which is not a ")
								TEXT("subobject of the property owner; provide a \"refPath\" to repoint ")
								TEXT("it explicitly."),
								*GetPropertyDisplayName(Property), *Existing->GetPathName()));
						}
						return ToolsetJsonDataToStruct(
							JsonObject.ToSharedRef(), Existing->GetClass(), Existing, Context.OutDiagnostics,
							Context.Outer);
					}

					return RejectWith(FString::Printf(
						TEXT("instanced property '%s' has no existing instance to edit; give it a ")
						TEXT("\"refPath\" naming the class to create (e.g. {\"refPath\": ")
						TEXT("\"/Script/Module.ClassName\", ...}). Valid classes derive from %s."),
						*GetPropertyDisplayName(Property), *InstancedProperty->PropertyClass->GetPathName()));
				}
				else if (!JsonObject->HasField(TEXT("refPath")) && !IsRequiredNonNullableParam(Property))
				{
					// Required params instead fall through to the rejection below.
					return true;
				}
			}

			// Raise error if null property is a function param and is not either 1) explicitly a
			// FOptionalProperty, or 2) a reference with a default value of null.
			if (IsRequiredNonNullableParam(Property))
			{
				return RejectWith(FString::Printf(TEXT("%s is not valid value for property '%s'"),
					*RefPath, *GetPropertyDisplayName(Property)));
			}
		}
		else
		{
			// Reject bare package paths (e.g. /Game/Foo/Bar) that are missing the
			// Package.Object separator. Paths with a dot are passed through to the
			// type-specific branches below which perform their own validation.
			if (FPackageName::ObjectPathToPathWithinPackage(RefPath).IsEmpty())
			{
				return RejectWith(FString::Printf(TEXT("%s is not a valid object path for property '%s'"),
					*RefPath, *GetPropertyDisplayName(Property)));
			}

			FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
			const FClassProperty* ClassProperty = CastField<const FClassProperty>(Property);
			const FSoftClassProperty* SoftClassProperty = CastField<const FSoftClassProperty>(Property);

			if (ClassProperty || SoftClassProperty ||
				(ObjectProperty && ObjectProperty->PropertyClass == UClass::StaticClass()))
			{
				const UClass* MetaClass = ClassProperty ? ClassProperty->MetaClass :
										  (SoftClassProperty ? SoftClassProperty->MetaClass : nullptr);
				UObject* Object = FSoftObjectPath(RefPath).ResolveObject();
				if (!Object)
				{
					Object = FSoftObjectPath(RefPath).TryLoad();
				}
				if (Object && !IsValid(Object))
				{
					return RejectDestroyed(RefPath, Property);
				}
				if (!Object || !Object->IsA(UClass::StaticClass()))
				{
					return RejectWith(FString::Printf(TEXT("%s is not valid %s for property '%s'"),
						*RefPath, *UClass::StaticClass()->GetName(), *GetPropertyDisplayName(Property)));
				}
				else if (MetaClass && !Cast<UClass>(Object)->IsChildOf(MetaClass))
				{
					return RejectWith(FString::Printf(TEXT("%s is not valid %s for property '%s'"),
						*RefPath, *MetaClass->GetName(), *GetPropertyDisplayName(Property)));
				}
				if (!IsClassAllowedByClassViewer(Cast<UClass>(Object)))
				{
					return RejectWith(FString::Printf(
						TEXT("%s is not an allowed class for property '%s': excluded by the project's class filter"),
						*RefPath, *GetPropertyDisplayName(Property)));
				}
				if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property, Object))
				{
					return false;
				}

				// Set property value directly via FSoftObjectPath resolution.
				// ImportText_Direct uses FPropertyHelpers::ReadToken which stops at '[' and ' '
				// characters, truncating paths with bracket-named subobjects.
				if (ClassProperty)
				{
					ClassProperty->SetObjectPropertyValue(OutValue, Cast<UClass>(Object));
				}
				else if (ObjectProperty)
				{
					ObjectProperty->SetObjectPropertyValue(OutValue, Object);
				}
				else
				{
					// FSoftClassProperty: fall through to ImportText_Direct
					FStringOutputDevice ImportError;
					Property->ImportText_Direct(*RefPath, OutValue, nullptr, 0, &ImportError);
					if (!ImportError.IsEmpty())
					{
						return RejectWith(ImportError);
					}
				}
				return true;
			}
			else if (ObjectProperty)
			{
				if (ObjectProperty->HasAnyPropertyFlags(CPF_PersistentInstance))
				{
					// refPath may be a class path (new instance) or a subobject path
					// (round-tripped from get_properties). Try class first, then object.
					UClass* SubClass = FSoftClassPath(RefPath).TryLoadClass<UObject>();
					// TryLoadClass resolves through FindObject too, so a class path can name a destroyed class.
					if (SubClass && !IsValid(SubClass))
					{
						return RejectDestroyed(RefPath, Property);
					}
					UObject* ResolvedObj = nullptr;
					if (!SubClass)
					{
						ResolvedObj = FSoftObjectPath(RefPath).ResolveObject();
						if (ResolvedObj)
						{
							if (!IsValid(ResolvedObj))
							{
								return RejectDestroyed(RefPath, Property);
							}
							SubClass = ResolvedObj->GetClass();
						}
					}
					if (!SubClass || !SubClass->IsChildOf(ObjectProperty->PropertyClass))
					{
						return RejectWith(FString::Printf(TEXT("%s is not a valid subclass of %s for property '%s'"),
							*RefPath, *ObjectProperty->PropertyClass->GetName(),
							*GetPropertyDisplayName(Property)));
					}
					// Back-calculating from GetOffset_ForInternal() is UB for struct member properties
					// (the offset is relative to the struct, not a UObject), so we never do it.
					UObject* ImportOuter = Context.Outer;
					UObject* Target = nullptr;
					bool bCreateNew = false;
					if (ResolvedObj)
					{
						// Subobject path: verify the resolved object is within the outer's hierarchy.
						// Use IsIn() rather than a strict GetOuter() == ImportOuter check so that
						// transitively-owned subobjects (e.g. sub-sub-objects) are also accepted.
						if (!ImportOuter || !ResolvedObj->IsIn(ImportOuter))
						{
							return RejectWith(FString::Printf(
								TEXT("%s is not a subobject of the property owner for instanced property '%s'"),
								*RefPath, *GetPropertyDisplayName(Property)));
						}
						Target = ResolvedObj;
					}
					else
					{
						// Class path -- create a new instance with the correct outer.
						if (!ImportOuter)
						{
							return RejectWith(FString::Printf(
								TEXT("no outer provided for instanced property '%s', cannot create new object"),
								*GetPropertyDisplayName(Property)));
						}
						UObject* Existing = ObjectProperty->GetObjectPropertyValue(OutValue);
						bCreateNew = !Existing || Existing->GetClass() != SubClass || !Existing->IsIn(ImportOuter);
						if (bCreateNew)
						{
							// A brand-new instance of SubClass makes ImportOuter's package hard-reference
							// SubClass's package, same as any other reference write - unlike reusing
							// Existing, which was already owned (and already checked) before this call.
							if (!IsClassAllowedByClassViewer(SubClass))
							{
								return RejectWith(FString::Printf(
									TEXT("%s is not an allowed class for property '%s': excluded by the ")
									TEXT("project's class filter"),
									*RefPath, *GetPropertyDisplayName(Property)));
							}
							if (!CheckAssetReferenceFilter(ImportOuter, RefPath, Property, SubClass))
							{
								return false;
							}
						}
						Target = bCreateNew ? NewObject<UObject>(ImportOuter, SubClass) : Existing;
					}

					// "refPath" is the selector, not a member, so it's stripped to avoid a spurious
					// unmatched-key error. Passes Target as Outer so nested reference fields (e.g.
					// another object/class reference inside these inline fields) are still checked
					// against the asset-reference and class-viewer filters.
					if (JsonValue->Type == EJson::Object)
					{
						TSharedRef<FJsonObject> InlineFields = MakeShared<FJsonObject>();
						InlineFields->Values = JsonValue->AsObject()->Values;
						InlineFields->Values.Remove(TEXT("refPath"));
						if (InlineFields->Values.Num() > 0 &&
							!ToolsetJsonDataToStruct(
								InlineFields, Target->GetClass(), Target, Context.OutDiagnostics, Target))
						{
							// On failure the property is left untouched, so a freshly created instance
							// is now unreferenced; mark it garbage rather than orphan it under the
							// outer. A reused or resolved instance isn't ours to destroy: it existed
							// before this call and stays referenced elsewhere regardless of whether
							// the property ends up repointed to it.
							if (bCreateNew)
							{
								Target->MarkAsGarbage();
							}
							return false;
						}
					}

					ObjectProperty->SetObjectPropertyValue(OutValue, Target);
					return true;
				}
				else
				{
					UObject* Object = FSoftObjectPath(RefPath).ResolveObject();
					if (!Object)
					{
						Object = FSoftObjectPath(RefPath).TryLoad();
					}
					if (Object && !IsValid(Object))
					{
						return RejectDestroyed(RefPath, Property);
					}
					if (!Object || !Object->IsA(ObjectProperty->PropertyClass))
					{
						return RejectWith(FString::Printf(TEXT("%s is not valid %s for property '%s'"),
							*RefPath, *ObjectProperty->PropertyClass->GetName(),
							*GetPropertyDisplayName(Property)));
					}
					if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property, Object))
					{
						return false;
					}

					// Set property value directly: bypasses ImportText_Direct's broken
					// tokenizer, which truncates paths at '[' bracket characters.
					ObjectProperty->SetObjectPropertyValue(OutValue, Object);
					return true;
				}
			}
			// Validate soft references using Asset Registry
			else if (FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(Property))
			{
				FString ErrorMessage;
				if (!ValidateSoftReferenceType(RefPath, SoftObjectProperty->PropertyClass, ErrorMessage))
				{
					return RejectWith(FString::Printf(TEXT("%s '%s'"),
						*ErrorMessage, *GetPropertyDisplayName(Property)));
				}
				if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property))
				{
					return false;
				}
			}
			else if (FWeakObjectProperty* WeakObjectProperty = CastField<FWeakObjectProperty>(Property))
			{
				// WeakObjectProperty: validate using Asset Registry (permissive for runtime objects)
				// Weak references typically point to objects that are already loaded
				FString ErrorMessage;
				if (!ValidateSoftReferenceType(RefPath, WeakObjectProperty->PropertyClass, ErrorMessage))
				{
					return RejectWith(FString::Printf(TEXT("%s '%s'"),
						*ErrorMessage, *GetPropertyDisplayName(Property)));
				}
				if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property))
				{
					return false;
				}
			}
			else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				const UScriptStruct* ScriptStruct = StructProperty->Struct;

				if (ScriptStruct == FSoftObjectPath::StaticStruct())
				{
					// FSoftObjectPath: generic soft reference to any UObject
					// No specific class constraint, so we can only check if asset exists
					FAssetRegistryModule& AssetRegistryModule =
						FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
					FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(RefPath));

					// Permissive: only log warning if not found, don't error
					if (!AssetData.IsValid())
					{
						UE_LOGF(LogToolsetRegistry, Warning,
							   "Soft reference path '%ls' not found in Asset Registry for property '%ls'",
							   *RefPath, *GetPropertyDisplayName(Property));
					}
					if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property))
					{
						return false;
					}
				}
				else if (ScriptStruct == FSoftClassPath::StaticStruct())
				{
					// FSoftClassPath: validate it's actually a class
					FAssetRegistryModule& AssetRegistryModule =
						FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
					FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(RefPath));

					if (AssetData.IsValid())
					{
						UClass* AssetClass = AssetData.GetClass();
						// Native class assets pass the direct UClass check. UBlueprint-backed
						// class assets are editor-only content -- in cooked builds BPs are baked
						// to UBlueprintGeneratedClass (which IS-A UClass), so the direct check
						// covers them there. The UBlueprint branch is only reachable in editor,
						// where Engine is linked (see ToolsetRegistry.Build.cs).
						const bool bIsValidClassAsset = AssetClass && (
							AssetClass->IsChildOf(UClass::StaticClass())
#if WITH_EDITOR
							|| AssetClass->IsChildOf(UBlueprint::StaticClass())
#endif
						);
						if (AssetClass && !bIsValidClassAsset)
						{
							return RejectWith(FString::Printf(TEXT("%s is not a valid class for property '%s'"),
								*RefPath, *GetPropertyDisplayName(Property)));
						}

						// Best-effort: only checked when the class is already resolvable without
						// loading, matching this branch's no-forced-load stance for soft references.
						UObject* ResolvedObject = FSoftObjectPath(RefPath).ResolveObject();
						UClass* ReferencedClass = Cast<UClass>(ResolvedObject);
#if WITH_EDITOR
						if (!ReferencedClass)
						{
							if (UBlueprint* Blueprint = Cast<UBlueprint>(ResolvedObject))
							{
								ReferencedClass = Blueprint->GeneratedClass;
							}
						}
#endif
						if (ReferencedClass && !IsClassAllowedByClassViewer(ReferencedClass))
						{
							return RejectWith(FString::Printf(
								TEXT("%s is not an allowed class for property '%s': excluded by the ")
								TEXT("project's class filter"),
								*RefPath, *GetPropertyDisplayName(Property)));
						}
						if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property, ReferencedClass))
						{
							return false;
						}
					}
					else if (!CheckAssetReferenceFilter(Context.Outer, RefPath, Property))
					{
						return false;
					}
				}
			}
		}

		// Fallback for non-object properties (soft refs, struct paths, etc.)
		FStringOutputDevice ImportError;
		Property->ImportText_Direct(*RefPath, OutValue, nullptr, 0, &ImportError);
		if (!ImportError.IsEmpty())
		{
			return RejectWith(ImportError);
		}
		return true;
	}
}
