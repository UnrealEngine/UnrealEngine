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
#include "PropertyAccessCheck.h"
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
		// Shared verb-leading fragments for the property-flags denials (both build configs).
		auto FlagsReason = [](EPropertyAccessResultFlags Access) -> FString
		{
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::ReadOnly))
			{
				return TEXT("is read-only");
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditTemplate))
			{
				return TEXT("cannot be edited on templates/CDOs");
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditInstance))
			{
				return TEXT("cannot be edited on instances");
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::AccessProtected))
			{
				return TEXT("is not marked for Blueprint or editor access");
			}
			return TEXT("is not editable from script");
		};

#if WITH_EDITOR
		using namespace UE::PropertyEditor;
		const FPropertyAccessResult Result = UE::PropertyEditor::CheckCanSetProperty(Object, Property);
		switch (Result.Denial)
		{
		case EPropertyAccessDenial::Allowed:
			return MakeValue();
		case EPropertyAccessDenial::CannotEditChange:
			return MakeError(TEXT("is not editable via the property editor (CanEditChange)"));
		case EPropertyAccessDenial::DisabledByEditCondition:
			return MakeError(FString::Printf(TEXT("is disabled by its EditCondition (%s)"), *Result.Detail));
		case EPropertyAccessDenial::PermissionListFiltered:
			return MakeError(TEXT("is not permitted by the active property allow-list"));
		default:
			// Everything else came from the property-flags gate, which shares one message shape.
			return MakeError(FlagsReason(Result.AccessFlags));
		}
#else
		if (!Property)
		{
			return MakeValue();
		}

		const bool bOwnerIsTemplate = Object && PropertyAccessUtil::IsObjectTemplate(Object);
		const EPropertyAccessResultFlags Access = PropertyAccessUtil::CanSetPropertyValue(
			Property, PropertyAccessUtil::EditorReadOnlyFlags, bOwnerIsTemplate);
		if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::PermissionDenied))
		{
			return MakeError(FlagsReason(Access));
		}
		return MakeValue();
#endif // WITH_EDITOR
	}
}
