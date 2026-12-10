// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GatherTextMetaDataHelper.h"

#include "Commandlets/GatherTextLocRecord.h"
#include "Internationalization/InternationalizationManifest.h"
#include "Logging/StructuredLog.h"
#include "Misc/PackageName.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

#include <type_traits>

DEFINE_LOG_CATEGORY_STATIC(LogGatherTextMetaDataHelper, Log, All);

namespace UE::GatherTextMetaDataHelper::Private
{
	static bool IsBPVisibleFunction(const UFunction* Func)
	{
		return Func->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintEvent | FUNC_BlueprintPure);
	}

	static bool IsCallInEditorFunction(const UFunction* Func)
	{
		// CallInEditor function with no required parameters renders as a clickable button on the details panel
		return Func->GetBoolMetaData(TEXT("CallInEditor")) && Func->ParmsSize == 0;
	}

	static bool IsUserFacingFunction(const UFunction* Func)
	{
		// User-facing functions: callable/visible in Blueprint graphs or shown as a details-panel button
		return IsBPVisibleFunction(Func) || IsCallInEditorFunction(Func);
	}

	static bool IsUserFacingProperty(const FProperty* Prop)
	{
		// Direct visibility: details-panel edit, BP read, BP delegate binding/call.
		if (Prop->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible | CPF_BlueprintAssignable | CPF_BlueprintCallable))
		{
			return true;
		}
		// Indirect: function parameter/return of a BP-visible function.
		if (Prop->HasAnyPropertyFlags(CPF_Parm))
		{
			if (const UFunction* OwnerFunc = Prop->GetOwner<UFunction>())
			{
				return IsBPVisibleFunction(OwnerFunc);
			}
		}
		return false;
	}

	static bool IsUserFacingStruct(const UStruct* Struct)
	{
		if (Struct->GetBoolMetaData(TEXT("BlueprintType"))) // [UCLASS|USTRUCT](BlueprintType)
		{
			return true;
		}
		if (const UClass* Class = Cast<UClass>(Struct))
		{
			return Class->GetBoolMetaDataHierarchical(TEXT("BlueprintType"))   // inherited BlueprintType
				|| Class->GetBoolMetaDataHierarchical(TEXT("IsBlueprintBase")) // Blueprintable
				|| Class->HasMetaData(TEXT("BlueprintSpawnableComponent"));
		}
		return false;
	}

	// Walks container/optional wrappers down to the leaf property and adds any referenced UEnum types.
	static void PushReferencedEnums(const FProperty* Prop, TSet<const UEnum*>& OutEnums)
	{
		if (!Prop)
		{
			return;
		}
		if (const FEnumProperty* EnumProp = CastField<const FEnumProperty>(Prop))
		{
			if (UEnum* Enum = EnumProp->GetEnum())
			{
				OutEnums.Add(Enum);
			}
			return;
		}
		if (const FByteProperty* ByteProp = CastField<const FByteProperty>(Prop))
		{
			if (UEnum* Enum = ByteProp->Enum)
			{
				OutEnums.Add(Enum);
			}
			return;
		}
		if (const FArrayProperty* ArrayProp = CastField<const FArrayProperty>(Prop))
		{
			PushReferencedEnums(ArrayProp->Inner, OutEnums);
			return;
		}
		if (const FSetProperty* SetProp = CastField<const FSetProperty>(Prop))
		{
			PushReferencedEnums(SetProp->ElementProp, OutEnums);
			return;
		}
		if (const FMapProperty* MapProp = CastField<const FMapProperty>(Prop))
		{
			PushReferencedEnums(MapProp->KeyProp, OutEnums);
			PushReferencedEnums(MapProp->ValueProp, OutEnums);
			return;
		}
		if (const FOptionalProperty* OptionalProp = CastField<const FOptionalProperty>(Prop))
		{
			PushReferencedEnums(OptionalProp->GetValueProperty(), OutEnums);
			return;
		}
	}
}

FGatherTextMetaDataHelper::FGatherTextMetaDataHelper(TSharedPtr<FLocTextHelper> InGatherManifestHelper, TSharedPtr<UE::GatherText::FTextSites> InTextSites)
	: GatherManifestHelper(MoveTemp(InGatherManifestHelper))
	, TextSites(MoveTemp(InTextSites))
{
}

void FGatherTextMetaDataHelper::SetShouldGatherFromEditorOnlyData(const bool bValue)
{
	bShouldGatherFromEditorOnlyData = bValue;
}

void FGatherTextMetaDataHelper::SetOnlyGatherUserFacingMetaData(const bool bValue)
{
	bOnlyGatherUserFacingMetaData = bValue;
	if (bValue && UserFacingEnums.Num() == 0)
	{
		CollectUserFacingEnums();
	}
}

void FGatherTextMetaDataHelper::CollectUserFacingEnums()
{
	using namespace UE::GatherTextMetaDataHelper::Private;

	for (TObjectIterator<UStruct> StructIt; StructIt; ++StructIt)
	{
		UStruct* Struct = *StructIt;
		if (!FPackageName::IsScriptPackage(FNameBuilder(Struct->GetPackage()->GetFName())))
		{
			continue;
		}

		// Direct properties on the struct/class and parameters of BP-visible functions (since UFunction is also a UStruct)
		for (TFieldIterator<FProperty> FieldIt(Struct, EFieldIterationFlags::None); FieldIt; ++FieldIt)
		{
			if (IsUserFacingProperty(*FieldIt))
			{
				PushReferencedEnums(*FieldIt, UserFacingEnums);
			}
		}
	}
}

void FGatherTextMetaDataHelper::SetGatherParameters(TArray<FString> InInputKeys, TArray<FString> InOutputNamespaces, TArray<FString> InOutputKeys)
{
	InputKeys = MoveTemp(InInputKeys);
	OutputNamespaces = MoveTemp(InOutputNamespaces);
	OutputKeys = MoveTemp(InOutputKeys);
	checkf(InputKeys.Num() == OutputNamespaces.Num(), TEXT("InputKeys must have the same number of entries as OutputNamespaces"));
	checkf(InputKeys.Num() == OutputKeys.Num(), TEXT("InputKeys must have the same number of entries as OutputKeys"));
}

bool FGatherTextMetaDataHelper::IsConfigured() const
{
	return InputKeys.Num() > 0;
}

void FGatherTextMetaDataHelper::SetFieldTypesFromStrings(const TArray<FString>& TypeNames, const bool bInclude, const TCHAR* LogContext)
{
	if (TypeNames.Num() == 0)
	{
		return;
	}

	TArray<FFieldClassFilter>& OutFieldTypes = bInclude ? FieldTypesToInclude : FieldTypesToExclude;

	TArray<FFieldClassFilter> AllFieldTypes;
	// FField types
	{
		for (const FFieldClass* FieldClass : FFieldClass::GetAllFieldClasses())
		{
			AllFieldTypes.Emplace(FieldClass);
		}
	}
	// UField types
	{
		TArray<UClass*> AllUFieldClasses;
		AllUFieldClasses.Add(UField::StaticClass());
		GetDerivedClasses(UField::StaticClass(), AllUFieldClasses);
		for (const UClass* FieldClass : AllUFieldClasses)
		{
			AllFieldTypes.Emplace(FieldClass);
		}
	}

	for (const FString& FieldTypeStr : TypeNames)
	{
		const bool bIsWildcard = FieldTypeStr.GetCharArray().Contains(TEXT('*')) || FieldTypeStr.GetCharArray().Contains(TEXT('?'));
		if (bIsWildcard)
		{
			for (const FFieldClassFilter& FieldTypeFilter : AllFieldTypes)
			{
				if (FieldTypeFilter.GetName().MatchesWildcard(FieldTypeStr))
				{
					OutFieldTypes.Emplace(FieldTypeFilter);
				}
			}
		}
		else
		{
			const FFieldClass* FieldClass = FFieldClass::GetNameToFieldClassMap().FindRef(*FieldTypeStr);
			const UClass* UFieldClass = FindFirstObject<UClass>(*FieldTypeStr, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("GatherTextMetaDataHelper: Looking for field types to include or exclude"));
			if (!FieldClass && !UFieldClass)
			{
				UE_LOGFMT(LogGatherTextMetaDataHelper, Warning, "Field Type {fieldType} was not found{context}. Did you forget a ModulesToPreload entry?",
					("fieldType", *FieldTypeStr),
					("context", LogContext ? FString::Printf(TEXT(" (from '%s')"), LogContext) : FString())
				);
				continue;
			}

			if (FieldClass)
			{
				OutFieldTypes.Emplace(FieldClass);
			}

			if (UFieldClass)
			{
				check(UFieldClass->IsChildOf<UField>());
				OutFieldTypes.Emplace(UFieldClass);
			}
		}
	}
}

void FGatherTextMetaDataHelper::SetFieldOwnerTypesFromStrings(const TArray<FString>& TypeNames, const bool bInclude, const TCHAR* LogContext)
{
	if (TypeNames.Num() == 0)
	{
		return;
	}
	
	TArray<const UStruct*>& OutFieldOwnerTypes = bInclude ? FieldOwnerTypesToInclude : FieldOwnerTypesToExclude;

	TArray<const UStruct*> AllFieldOwnerClassTypes;
	TArray<const UStruct*> AllFieldOwnerScriptStructTypes;
	GetObjectsOfClass(UClass::StaticClass(), (TArray<UObject*>&)AllFieldOwnerClassTypes, false);
	GetObjectsOfClass(UScriptStruct::StaticClass(), (TArray<UObject*>&)AllFieldOwnerScriptStructTypes, false);

	for (const FString& FieldOwnerTypeStr : TypeNames)
	{
		const bool bIsWildcard = FieldOwnerTypeStr.GetCharArray().Contains(TEXT('*')) || FieldOwnerTypeStr.GetCharArray().Contains(TEXT('?'));
		if (bIsWildcard)
		{
			auto AddFieldOwnersMatchingWildcard = [&FieldOwnerTypeStr, &OutFieldOwnerTypes](const TArray<const UStruct*>& AllFieldOwnerTypes)
			{
				for (const UStruct* FieldOwnerType : AllFieldOwnerTypes)
				{
					if (FieldOwnerType->GetName().MatchesWildcard(FieldOwnerTypeStr))
					{
						OutFieldOwnerTypes.Add(FieldOwnerType);
					}
				}
			};
			AddFieldOwnersMatchingWildcard(AllFieldOwnerClassTypes);
			AddFieldOwnersMatchingWildcard(AllFieldOwnerScriptStructTypes);
		}
		else
		{
			const UStruct* FieldOwnerType = FindFirstObject<UStruct>(*FieldOwnerTypeStr, EFindFirstObjectOptions::EnsureIfAmbiguous);
			if (!FieldOwnerType)
			{
				UE_LOGFMT(LogGatherTextMetaDataHelper, Warning, "Field Owner Type {fieldOwner} was not found{context}. Did you forget a ModulesToPreload entry?",
					("fieldOwner", *FieldOwnerTypeStr),
					("context", LogContext ? FString::Printf(TEXT(" (from '%s')"), LogContext) : FString())
				);
				continue;
			}

			OutFieldOwnerTypes.Add(FieldOwnerType);
			if (const UClass* FieldOwnerClass = Cast<UClass>(FieldOwnerType))
			{
				GetDerivedClasses(FieldOwnerClass, (TArray<UClass*>&)OutFieldOwnerTypes);
			}
			if (FieldOwnerType == UScriptStruct::StaticClass())
			{
				// Structs don't have a catch-all base, so we allow ScriptStruct to mean "all struct types"
				OutFieldOwnerTypes.Append(AllFieldOwnerScriptStructTypes);
			}
		}
	}
}

void FGatherTextMetaDataHelper::SetFieldOuterTypesFromStrings(const TArray<FString>& TypeNames, const bool bInclude, const TCHAR* LogContext)
{
	if (TypeNames.Num() == 0)
	{
		return;
	}

	TArray<const UStruct*>& OutFieldOuterTypes = bInclude ? FieldOuterTypesToInclude : FieldOuterTypesToExclude;

	TArray<const UStruct*> AllFieldOuterClassTypes;
	TArray<const UStruct*> AllFieldOuterScriptStructTypes;
	GetObjectsOfClass(UClass::StaticClass(), (TArray<UObject*>&)AllFieldOuterClassTypes, false);
	GetObjectsOfClass(UScriptStruct::StaticClass(), (TArray<UObject*>&)AllFieldOuterScriptStructTypes, false);

	for (const FString& FieldOuterTypeStr : TypeNames)
	{
		const bool bIsWildcard = FieldOuterTypeStr.GetCharArray().Contains(TEXT('*')) || FieldOuterTypeStr.GetCharArray().Contains(TEXT('?'));
		if (bIsWildcard)
		{
			auto AddFieldOuterTypesMatchingWildcard = [&FieldOuterTypeStr, &OutFieldOuterTypes](const TArray<const UStruct*>& AllFieldOuterTypes)
			{
				for (const UStruct* Candidate : AllFieldOuterTypes)
				{
					if (Candidate->GetName().MatchesWildcard(FieldOuterTypeStr))
					{
						OutFieldOuterTypes.Add(Candidate);
					}
				}
			};
			AddFieldOuterTypesMatchingWildcard(AllFieldOuterClassTypes);
			AddFieldOuterTypesMatchingWildcard(AllFieldOuterScriptStructTypes);
		}
		else
		{
			const UStruct* OuterType = FindFirstObject<UStruct>(*FieldOuterTypeStr, EFindFirstObjectOptions::EnsureIfAmbiguous);
			if (!OuterType)
			{
				UE_LOGFMT(LogGatherTextMetaDataHelper, Warning, "Field Outer Type {fieldOuter} not found{context}",
					("fieldOuter", *FieldOuterTypeStr),
					("context", LogContext ? FString::Printf(TEXT(" (from '%s')"), LogContext) : FString())
				);
				continue;
			}

			OutFieldOuterTypes.Add(OuterType);

			if (const UClass* OuterClass = Cast<UClass>(OuterType))
			{
				GetDerivedClasses(OuterClass, (TArray<UClass*>&)OutFieldOuterTypes);
			}
		}
	}
}

void FGatherTextMetaDataHelper::GatherTextFromField(UField* Field, const FName InPlatformName, const UE::GatherText::FTextSite* InSite) const
{
	// For structs, also gather the new non-object field values.
	if (UStruct* Struct = Cast<UStruct>(Field))
	{
		for (TFieldIterator<FField> FieldIt(Struct, EFieldIterationFlags::None); FieldIt; ++FieldIt)
		{
			GatherTextFromField(*FieldIt, InPlatformName, InSite);
		}
	}

	if (ShouldGatherFromField(Field, false))
	{
		// Gather for object.
		{
			EnsureFieldDisplayNameImpl(Field, false);
			GatherTextFromFieldImpl(Field, InPlatformName, InSite);
		}

		// For enums, also gather for enum values.
		if (UEnum* Enum = Cast<UEnum>(Field))
		{
			const int32 ValueCount = Enum->NumEnums();
			for (int32 i = 0; i < ValueCount; ++i)
			{
				if (!Enum->HasMetaData(TEXT("DisplayName"), i))
				{
					Enum->SetMetaData(TEXT("DisplayName"), *FName::NameToDisplayString(Enum->GetAuthoredNameStringByIndex(i), false), i);
				}

				for (int32 j = 0; j < InputKeys.Num(); ++j)
				{
					FStringFormatNamedArguments PatternArguments;
					PatternArguments.Add(TEXT("FieldPath"), Enum->GetFullGroupName(false) + TEXT(".") + Enum->GetNameStringByIndex(i));

					if (Enum->HasMetaData(*InputKeys[j], i))
					{
						const FString& MetaDataValue = Enum->GetMetaData(*InputKeys[j], i);
						if (FText::ShouldGatherForLocalization(MetaDataValue))
						{
							PatternArguments.Add(TEXT("MetaDataValue"), MetaDataValue);

							const FString Namespace = OutputNamespaces[j];
							FLocItem LocItem(MetaDataValue);
							FManifestContext Context;
							Context.Key = FString::Format(*OutputKeys[j], PatternArguments);
							Context.SourceLocation = FString::Printf(TEXT("%s:%s [EnumEntry %s meta-data]"), *Enum->GetPathName(), *Enum->GetNameStringByIndex(i), *InputKeys[j]);
							Context.PlatformName = InPlatformName;
							GatherManifestHelper->AddSourceText(Namespace, LocItem, Context);
							RecordTextSite(Namespace, Context, InSite);
						}
					}
				}
			}
		}
	}
}

void FGatherTextMetaDataHelper::GatherTextFromField(FField* Field, const FName InPlatformName, const UE::GatherText::FTextSite* InSite) const
{
	FProperty* Property = CastField<FProperty>(Field);
	if (ShouldGatherFromField(Field, Property && Property->HasAnyPropertyFlags(CPF_EditorOnly)))
	{
		EnsureFieldDisplayNameImpl(Field, Field->IsA(FBoolProperty::StaticClass()));
		GatherTextFromFieldImpl(Field, InPlatformName, InSite);
	}
}

template <typename FieldType>
bool FGatherTextMetaDataHelper::ShouldGatherFromField(const FieldType* Field, const bool bIsEditorOnly) const
{
	auto ShouldGatherFieldByType = [this, Field]()
	{
		if (FieldTypesToInclude.Num() == 0 && FieldTypesToExclude.Num() == 0)
		{
			return true;
		}

		const auto* FieldClass = Field->GetClass();
		auto TestClassFilter = [FieldClass](const TArray<FFieldClassFilter>& InFieldTypeFilters)
		{
			for (const FFieldClassFilter& FieldTypeFilter : InFieldTypeFilters)
			{
				if (FieldTypeFilter.TestClass(FieldClass))
				{
					return true;
				}
			}
			return false;
		};

		return (FieldTypesToInclude.Num() == 0 || TestClassFilter(FieldTypesToInclude))
			&& (FieldTypesToExclude.Num() == 0 || !TestClassFilter(FieldTypesToExclude));
	};

	auto ShouldGatherFieldByOwnerType = [this, Field]()
	{
		if (FieldOwnerTypesToInclude.Num() == 0 && FieldOwnerTypesToExclude.Num() == 0)
		{
			return true;
		}

		const UStruct* FieldOwnerType = Field->GetOwnerStruct();
		// The filter only contains native types, so this if this a non-native struct, walk up its super-chain to find the first native struct instead
		while (FieldOwnerType && !FPackageName::IsScriptPackage(FNameBuilder(FieldOwnerType->GetPackage()->GetFName())))
		{
			FieldOwnerType = FieldOwnerType->GetSuperStruct();
		}
		if (FieldOwnerType)
		{
			// Only properties and functions will have an owner struct type
			return (FieldOwnerTypesToInclude.Num() == 0 || FieldOwnerTypesToInclude.Contains(FieldOwnerType))
				&& (FieldOwnerTypesToExclude.Num() == 0 || !FieldOwnerTypesToExclude.Contains(FieldOwnerType));
		}

		return true;
	};

	auto ShouldGatherFieldByOuterType = [this, Field]()
	{
		if (FieldOuterTypesToInclude.Num() == 0 && FieldOuterTypesToExclude.Num() == 0)
		{
			return true;
		}

		UObject* FieldOuter = nullptr;
		if constexpr (std::is_base_of_v<FField, FieldType>)
		{
			FieldOuter = Field->GetOwnerUObject();
		}
		else
		{
			FieldOuter = Field->GetOuter();
		}

		if (FieldOuter)
		{
			if (const UStruct* FieldOuterType = Cast<UStruct>(FieldOuter))
			{
				return (FieldOuterTypesToInclude.Num() == 0 || FieldOuterTypesToInclude.Contains(FieldOuterType))
					&& (FieldOuterTypesToExclude.Num() == 0 || !FieldOuterTypesToExclude.Contains(FieldOuterType));
			}
		}

		return true;
	};

	auto ShouldGatherUserFacingMetaData = [this, Field]()
	{
		return !bOnlyGatherUserFacingMetaData || HasUserFacingMetaData(Field) || HasAuthoredDisplayName(Field);
	};

	return (!bIsEditorOnly || bShouldGatherFromEditorOnlyData)
		&& ShouldGatherFieldByType()
		&& ShouldGatherFieldByOwnerType()
		&& ShouldGatherFieldByOuterType()
		&& ShouldGatherUserFacingMetaData();
}

void FGatherTextMetaDataHelper::RecordTextSite(const FString& InNamespace, const FManifestContext& InContext, const UE::GatherText::FTextSite* InSite) const
{
	if (!TextSites)
	{
		return;
	}

	if (InSite)
	{
		TextSites->Add(*InSite, UE::GatherText::FManifestTextId(InNamespace, InContext));
	}
	else
	{
		TextSites->AddFromSourceLocation(InNamespace, InContext);
	}
}

template <typename FieldType>
void FGatherTextMetaDataHelper::GatherTextFromFieldImpl(FieldType* Field, const FName InPlatformName, const UE::GatherText::FTextSite* InSite) const
{
	for (int32 i = 0; i < InputKeys.Num(); ++i)
	{
		FStringFormatNamedArguments PatternArguments;
		PatternArguments.Add(TEXT("FieldPath"), Field->GetFullGroupName(false));

		if (Field->HasMetaData(*InputKeys[i]))
		{
			const FString& MetaDataValue = Field->GetMetaData(*InputKeys[i]);
			if (FText::ShouldGatherForLocalization(MetaDataValue))
			{
				PatternArguments.Add(TEXT("MetaDataValue"), MetaDataValue);

				const FString Namespace = OutputNamespaces[i];
				FLocItem LocItem(MetaDataValue);
				FManifestContext Context;
				Context.Key = FString::Format(*OutputKeys[i], PatternArguments);
				Context.SourceLocation = FString::Printf(TEXT("%s [%s %s meta-data]"), *Field->GetPathName(), *Field->GetClass()->GetName(), *InputKeys[i]);
				Context.PlatformName = InPlatformName;
				GatherManifestHelper->AddSourceText(Namespace, LocItem, Context);
				RecordTextSite(Namespace, Context, InSite);
			}
		}
	}
}

template <typename FieldType>
void FGatherTextMetaDataHelper::EnsureFieldDisplayNameImpl(FieldType* Field, const bool bIsBool) const
{
	if (!Field->HasMetaData(TEXT("DisplayName")))
	{
		Field->SetMetaData(TEXT("DisplayName"), *FName::NameToDisplayString(Field->GetAuthoredName(), bIsBool));
	}
}

template <typename FieldType>
bool FGatherTextMetaDataHelper::HasAuthoredDisplayName(const FieldType* Field) const
{
	if (Field->HasMetaData(TEXT("DisplayName")))
	{
		return true;
	}

	// Enums signal user-facing intent via UMETA(DisplayName="...") definition at least for one of the values
	if constexpr (!std::is_base_of_v<FField, FieldType>)
	{
		if (const UEnum* Enum = Cast<UEnum>(Field))
		{
			const int32 ValuesCount = Enum->NumEnums();
			for (int32 i = 0; i < ValuesCount; ++i)
			{
				if (Enum->HasMetaData(TEXT("DisplayName"), i))
				{
					return true;
				}
			}
		}
	}
	return false;
}

template <typename FieldType>
bool FGatherTextMetaDataHelper::HasUserFacingMetaData(const FieldType* Field) const
{
	using namespace UE::GatherTextMetaDataHelper::Private;

	if constexpr (std::is_base_of_v<FField, FieldType>)
	{
		// FProperty: visible to the details panel or Blueprint (directly, or as a parameter of a BP-visible function).
		if (const FProperty* Property = CastField<const FProperty>(Field))
		{
			return IsUserFacingProperty(Property);
		}
	}
	else
	{
		if (const UEnum* Enum = Cast<UEnum>(Field))
		{
			return UserFacingEnums.Contains(Enum);
		}
		if (const UFunction* Function = Cast<UFunction>(Field))
		{
			return IsUserFacingFunction(Function);
		}
		if (const UStruct* Struct = Cast<UStruct>(Field))
		{
			return IsUserFacingStruct(Struct);
		}
	}
	return false;
}
