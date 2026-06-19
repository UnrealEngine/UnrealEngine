// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetErrorReporting.h"

#include "Algo/LevenshteinDistance.h"
#include "Algo/Sort.h"
#include "Dom/JsonValue.h"
#include "Dom/JsonObject.h"
#include "UObject/StructOnScope.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"
#include "ToolsetRegistry/ToolsetJson.h"
#if WITH_EDITOR
#include "EditConditionEvaluator.h"
#endif

namespace UE::ToolsetRegistry::Internal
{
	void FStringSimilaritySummarizer::SortItems(TArray<FString>& Items) const
	{
		const FString& LocalTarget = Target;
		Algo::SortBy(Items, [&LocalTarget](const FString& Item) { return Algo::LevenshteinDistance(LocalTarget, Item); });
	}

	TSharedPtr<FJsonValue> BuildExemplarJson(const FProperty* Property)
	{
		using namespace ToolsetJson;

		// Allocate and default-initialize a temporary value for this property.
		const int32 Size = Property->GetElementSize() * Property->ArrayDim;
		const int32 Alignment = Property->GetMinAlignment();
		void* Temp = FMemory::Malloc(FMath::Max(Size, 1), FMath::Max(Alignment, 1));
		Property->InitializeValue(Temp);

		// For dynamic containers, add one default element so the shape is visible.
		if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper Helper(ArrayProp, Temp);
			Helper.AddValue();
		}
		else if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
		{
			FScriptSetHelper Helper(SetProp, Temp);
			Helper.AddDefaultValue_Invalid_NeedsRehash();
			Helper.Rehash();
		}
		else if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
		{
			FScriptMapHelper Helper(MapProp, Temp);
			Helper.AddDefaultValue_Invalid_NeedsRehash();
			Helper.Rehash();
		}

		// PropertyToJsonData takes a non-const FProperty* but only reads the property's type and
		// metadata; it never writes through the pointer, so the const_cast is safe.
		TSharedPtr<FJsonValue> Result = PropertyToJsonData(const_cast<FProperty*>(Property), Temp);

		Property->DestroyValue(Temp);
		FMemory::Free(Temp);
		return Result;
	}

	TSharedPtr<FJsonValue> BuildStructExemplarJson(const UStruct* Struct)
	{
		using namespace ToolsetJson;
		if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct))
		{
			FStructOnScope Scope(ScriptStruct);
			if (TSharedPtr<FJsonObject> Obj = StructToJsonData(ScriptStruct, Scope.GetStructMemory()))
			{
				return MakeShared<FJsonValueObject>(Obj);
			}
		}
		return nullptr;
	}

	TValueOrError<void, FString> CheckCanSetProperty(const UObject* Object, const FProperty* Property)
	{
		const bool bOwnerIsTemplate = Object && PropertyAccessUtil::IsObjectTemplate(Object);
		const EPropertyAccessResultFlags Access = PropertyAccessUtil::CanSetPropertyValue(
			Property, PropertyAccessUtil::EditorReadOnlyFlags, bOwnerIsTemplate);

		if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::PermissionDenied))
		{
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::ReadOnly))
			{
				return MakeError(TEXT("is read-only"));
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditTemplate))
			{
				return MakeError(TEXT("cannot be edited on templates/CDOs"));
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditInstance))
			{
				return MakeError(TEXT("cannot be edited on instances"));
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::AccessProtected))
			{
				return MakeError(TEXT("is not marked for Blueprint or editor access"));
			}
			return MakeError(TEXT("is not editable from script"));
		}
#if WITH_EDITOR
		if(Object && !Object->CanEditChange(Property))
		{
			return MakeError(TEXT("is not editable via the property editor (CanEditChange)"));
		}

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bEditable = !Object || EditConditionEvaluator::IsPropertyEditable(Property, Object->GetClass(), Object);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		if (!bEditable)
		{
			const FString Expr = Property->GetMetaData(TEXT("EditCondition"));
			return MakeError(FString::Printf(TEXT("is disabled by its EditCondition (%s)"), *Expr));
		}
#endif
		return MakeValue();
	}
}
