// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistry/ToolsetPropertyContainerElements.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "PropertyAccessCheck.h"
#include "UObject/Object.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

#include "ToolsetRegistry/CreatedSubObjectsScope.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/PropertyContainerAccessor.h"
#include "ToolsetRegistry/ToolsetErrorReporting.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ToolsetLibraryImpl.h"
#include "ToolsetRegistry/ToolsetPropertyPath.h"

namespace UE::ToolsetRegistry::Internal
{

// The builder of the notifications of an element edit of the array, set or map Resolved names on Object, once the edit gates of the
// container itself allow the edit. The error is a fragment to compose as "'<Path>' <error>".
TValueOrError<FPropertyContainerBuildChangeNotifyFunc, FString> OpenResolvedContainer(UObject* Object, const PropertyPath::FResolved& Resolved)
{
	const FProperty* ContainerProperty = Resolved.LeafProperty;
	const bool bIsContainer = ContainerProperty && (ContainerProperty->IsA<FArrayProperty>() || ContainerProperty->IsA<FSetProperty>() || ContainerProperty->IsA<FMapProperty>());
	if (!bIsContainer || ContainerProperty != Resolved.Chain.Last() || ContainerProperty->ArrayDim > 1)
	{
		TArray<PropertyPath::FSegment> Segments = PropertyPath::Parse(Resolved.Path).StealValue();
		if (Segments.Last().Subscript != PropertyPath::ESubscriptKind::None && Resolved.LeafStaticArrayIndex == INDEX_NONE)
		{
			Segments.Last().Subscript = PropertyPath::ESubscriptKind::None;
			return MakeError(FString::Printf(TEXT("names one element. Pass '%s' as the property, and the index or key of the element in the argument that takes it"), *PropertyPath::Render(Segments)));
		}
		return MakeError(FString(TEXT("is not an array, a set or a map, set its value with SetProperties")));
	}
	// A nested property is exposed through its leading property, whose flags are gated before the path is resolved.
	const bool bIsMemberOfObject = Resolved.Chain.Num() == 1;
	UE::PropertyEditor::FCanSetPropertyContext GateContext;
	GateContext.Property = ContainerProperty;
	GateContext.OwnerObject = Object;
	GateContext.OwnerStruct = bIsMemberOfObject ? Object->GetClass() : ContainerProperty->GetOwnerStruct();
	GateContext.ContainerMemory = bIsMemberOfObject ? static_cast<const void*>(Object) : static_cast<const void*>(static_cast<const uint8*>(Resolved.LeafAddress) - ContainerProperty->GetOffset_ForInternal());
	GateContext.bIgnorePropertyFlags = !bIsMemberOfObject;
	const UE::PropertyEditor::FPropertyAccessResult Access = UE::PropertyEditor::CheckCanSetProperty(GateContext);
	if (!Access.IsAllowed())
	{
		return MakeError(DescribeSetDenial(Access));
	}

	FPropertyImportContext NotifyContext;
	NotifyContext.Object = Object;
	NotifyContext.Chain = Resolved.Chain;
	NotifyContext.ElementIndices = Resolved.ElementIndices;
	return MakeValue(FPropertyContainerBuildChangeNotifyFunc(
		[NotifyContext, ContainerName = ContainerProperty->GetName()](EPropertyChangeType::Type ChangeType, int32 ElementIndex)
		{
			TMap<FString, int32> ElementIndices = NotifyContext.ElementIndices;
			ElementIndices.Add(ContainerName, ElementIndex);
			return BuildNotify(NotifyContext, ChangeType, ElementIndices);
		}));
}

// The address the path of Resolved gives its container on Object now, or null once the path names that container no more.
FPropertyContainerResolveFunc MakeContainerResolver(UObject* Object, const PropertyPath::FResolved& Resolved)
{
	return [Object, Path = Resolved.Path, ContainerProperty = Resolved.LeafProperty]() -> void*
	{
		const TValueOrError<PropertyPath::FResolved, FString> ResolvedNow = PropertyPath::ResolveOnObject(Object, Path, /*bForWrite=*/true);
		return ResolvedNow.HasValue() && ResolvedNow.GetValue().LeafProperty == ContainerProperty ? ResolvedNow.GetValue().LeafAddress : nullptr;
	};
}

// The refusal of an element edit by the container, as a fragment to compose as "'<Path>' <error>".
FString DescribeContainerEditRefusal(EPropertyContainerAccessResult Result)
{
	switch (Result)
	{
	case EPropertyContainerAccessResult::ContainerLost:
		return TEXT("was removed by its owner while it was notified of an element, so the elements after that one were left as they were. Read the property back with GetProperties");
	case EPropertyContainerAccessResult::ContainerChangedDuringIteration:
		return TEXT("was changed in size by its owner while its elements were being edited, so the indices no longer name the same elements. The edit stopped there. Read the property back with GetProperties");
	case EPropertyContainerAccessResult::FixedSize:
		return TEXT("has a fixed size (EditFixedSize), so no element can be added or removed");
	case EPropertyContainerAccessResult::ElementNotFound:
		return TEXT("holds no element equal to one of the values given");
	default:
		return TEXT("does not accept the values as its elements");
	}
}

FString DescribeMissingMapKeys(const FMapProperty* MapProperty, const void* MapMemory, TConstArrayView<FString> JsonKeys)
{
	check(!JsonKeys.IsEmpty());
	TArray<FString> Keys;
	FScriptMapHelper MapHelper(MapProperty, MapMemory);
	for (FScriptMapHelper::FIterator Iterator(MapHelper); Iterator; ++Iterator)
	{
		Keys.Add(MapKeyToJsonKey(MapProperty, MapHelper.GetKeyPtr(Iterator)));
	}
	const FString MissingKeys = FString::JoinBy(JsonKeys, TEXT(", "), [](const FString& JsonKey) { return FString::Printf(TEXT("'%s'"), *JsonKey); });
	return FString::Printf(TEXT("has no entry with the %s %s. Its keys are: %s"), JsonKeys.Num() == 1 ? TEXT("key") : TEXT("keys"), *MissingKeys, *FStringSimilaritySummarizer(JsonKeys[0]).Summarize(MoveTemp(Keys), TEXT("read them with GetProperties")));
}

// The elements of a JSON array, or the entries of a JSON object for a map, converted to the element type of an array, set or map
// property of Object, alive as long as this object.
// The sub-objects the conversion creates are marked as garbage with it, unless KeepCreatedSubObjects was called.
class FElementsFromJson
{
public:
	FElementsFromJson(UObject* InObject, FProperty* InContainerProperty)
		: Object(InObject)
		, ContainerProperty(InContainerProperty)
	{
		check(IsValid(Object));
		check(ContainerProperty);
		Container = ContainerProperty->AllocateAndInitializeValue();
		if (ContainerProperty->ContainsInstancedObjectProperty())
		{
			CreatedSubObjects.Emplace(Object);
		}
	}

	~FElementsFromJson()
	{
		ContainerProperty->DestroyAndFreeValue(Container);
	}

	UE_NONCOPYABLE(FElementsFromJson)

	// Why ElementsJson does not convert, as a fragment to compose as "'<Path>' <error>", or unset once GetValues holds the elements.
	TOptional<FString> Convert(const TSharedPtr<FJsonValue>& ElementsJson, const TCHAR* ExpectedJson)
	{
		using namespace UE::ToolsetRegistry::Internal::ToolsetJson;

		const FMapProperty* MapProperty = CastField<FMapProperty>(ContainerProperty);
		if (!ElementsJson.IsValid() || ElementsJson->Type != (MapProperty ? EJson::Object : EJson::Array))
		{
			return FString(ExpectedJson);
		}
		// The converter skips a null, which would add a default element to an array and leave a set or a map short of the values given.
		const TArray<TSharedPtr<FJsonValue>>* JsonElements = nullptr;
		if (!MapProperty && ElementsJson->TryGetArray(JsonElements) && JsonElements->ContainsByPredicate([](const TSharedPtr<FJsonValue>& Element) { return !Element.IsValid() || Element->IsNull(); }))
		{
			return FString::Printf(TEXT("is %s, which takes no null element"), ContainerProperty->IsA<FSetProperty>() ? TEXT("a set") : TEXT("an array"));
		}
		// FindLeafShapeMismatch walks the elements of an array or a set, and takes the value of a map entry on its own.
		FString ShapeProblem;
		bool bHasShapeProblem = FindLeafShapeMismatch(*ContainerProperty, ElementsJson, TEXT("values"), ShapeProblem);
		const TSharedPtr<FJsonObject>* JsonEntries = nullptr;
		if (MapProperty && ElementsJson->TryGetObject(JsonEntries))
		{
			for (const TPair<UE::FSharedString, TSharedPtr<FJsonValue>>& Entry : (*JsonEntries)->Values)
			{
				if (!Entry.Value.IsValid() || Entry.Value->IsNull())
				{
					return FString::Printf(TEXT("is a map, which takes no null value, and the key \"%s\" is given one"), *FString(Entry.Key.ToView()));
				}
				bHasShapeProblem = bHasShapeProblem || FindLeafShapeMismatch(*MapProperty->ValueProp, Entry.Value, FString::Printf(TEXT("values[%s]"), *FString(Entry.Key.ToView())), ShapeProblem);
			}
		}
		FString RefPath;
		if (JsonEditsExistingSubObject(ElementsJson, Object, RefPath))
		{
			return FString::Printf(TEXT("is given %s with fields, a sub-object that already exists and that an element edit does not change. Give only its \"refPath\" to reference it, or set its fields with SetProperties"), *RefPath);
		}
		if (bHasShapeProblem)
		{
			return FString::Printf(TEXT("does not accept the values as its elements: %s"), *ShapeProblem);
		}

		// Converted into an empty container, so the converter builds exactly the elements given.
		TArray<FJsonImportDiagnostic> Diagnostics;
		if (!JsonDataToProperty(ElementsJson, ContainerProperty, Container, Object, &Diagnostics, EJsonObjectImportFlags::ValidateValues) || !Diagnostics.IsEmpty())
		{
			TArray<FString> BadPaths;
			for (const FJsonImportDiagnostic& Diagnostic : Diagnostics)
			{
				BadPaths.Add(Diagnostic.Message.IsEmpty()
					? FString::Printf(TEXT("'%s'"), *Diagnostic.Path)
					: FString::Printf(TEXT("'%s' (%s)"), *Diagnostic.Path, *Diagnostic.Message));
			}
			FString Reason = TEXT("does not accept the values as its elements");
			if (!BadPaths.IsEmpty())
			{
				Reason += FString::Printf(TEXT(", refused at %s"), *FString::Join(BadPaths, TEXT(", ")));
			}
			if (const TSharedPtr<FJsonValue> Exemplar = BuildExemplarJson(ContainerProperty))
			{
				Reason += FString::Printf(TEXT(". Expected shape: %s"), *JsonToString(Exemplar.ToSharedRef()));
			}
			return Reason;
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(ContainerProperty))
		{
			FScriptArrayHelper ArrayHelper(ArrayProperty, Container);
			for (int32 ValueIndex = 0; ValueIndex < ArrayHelper.Num(); ++ValueIndex)
			{
				Values.Add(ArrayHelper.GetRawPtr(ValueIndex));
			}
		}
		else if (MapProperty)
		{
			FScriptMapHelper MapHelper(MapProperty, Container);
			for (FScriptMapHelper::FIterator Iterator(MapHelper); Iterator; ++Iterator)
			{
				Keys.Add(MapHelper.GetKeyPtr(Iterator));
				Values.Add(MapHelper.GetValuePtr(Iterator));
			}
		}
		else
		{
			FScriptSetHelper SetHelper(CastFieldChecked<FSetProperty>(ContainerProperty), Container);
			for (FScriptSetHelper::FIterator Iterator = SetHelper.CreateIterator(); Iterator; ++Iterator)
			{
				Values.Add(SetHelper.GetElementPtr(Iterator));
			}
		}
		return {};
	}

	// The key of each entry of a map, in the order of GetValues. Empty for an array or a set.
	const TArray<const void*>& GetKeys() const
	{
		return Keys;
	}

	const TArray<const void*>& GetValues() const
	{
		return Values;
	}

	void KeepCreatedSubObjects()
	{
		if (CreatedSubObjects.IsSet())
		{
			CreatedSubObjects->Keep();
		}
	}

	// Marks as garbage now the sub-objects the conversion created, before a notification lets an owner create its own.
	void DiscardCreatedSubObjects()
	{
		if (CreatedSubObjects.IsSet())
		{
			CreatedSubObjects->End();
		}
	}

private:
	UObject* Object;
	FProperty* ContainerProperty;
	void* Container = nullptr;
	// Set only for a property that can hold instanced sub-objects.
	TOptional<FCreatedSubObjectsScope> CreatedSubObjects;
	TArray<const void*> Keys;
	TArray<const void*> Values;
};

// The indices an add gave, or its refusal. The elements added before an add was stopped hold the sub-objects created for them.
TValueOrError<TArray<int32>, FString> FinishAdd(FElementsFromJson& NewElements, EPropertyContainerAccessResult Result, TArray<int32>&& AddedIndices)
{
	const bool bMayHaveAddedElements = Result == EPropertyContainerAccessResult::Success ||
		Result == EPropertyContainerAccessResult::ContainerLost ||
		Result == EPropertyContainerAccessResult::ContainerChangedDuringIteration;
	if (bMayHaveAddedElements)
	{
		NewElements.KeepCreatedSubObjects();
	}
	if (Result != EPropertyContainerAccessResult::Success)
	{
		return MakeError(DescribeContainerEditRefusal(Result));
	}
	return MakeValue(MoveTemp(AddedIndices));
}

TValueOrError<TArray<int32>, FString> AddMapElements(UObject* Object, FMapProperty* MapProperty, FPropertyMapAccessor Accessor, const TSharedPtr<FJsonValue>& ValuesJson, int32 Index)
{
	FElementsFromJson NewElements(Object, MapProperty);
	if (TOptional<FString> Problem = NewElements.Convert(ValuesJson, TEXT("is a map, so it takes the entries to add as a JSON object, such as {\"A\": 1}")))
	{
		return MakeError(MoveTemp(*Problem));
	}
	if (Index != INDEX_NONE)
	{
		return MakeError(FString(TEXT("is a map, which has no order, so entries are added with index -1")));
	}
	TArray<int32> AddedIndices;
	const EPropertyContainerAccessResult Result = Accessor.Add(NewElements.GetKeys(), NewElements.GetValues(), AddedIndices);
	if (Result == EPropertyContainerAccessResult::DuplicateElement)
	{
		TArray<FString> HeldKeys;
		for (const void* Key : NewElements.GetKeys())
		{
			if (Accessor.Find(Key) != INDEX_NONE)
			{
				HeldKeys.Add(FString::Printf(TEXT("\"%s\""), *MapKeyToJsonKey(MapProperty, Key)));
			}
		}
		if (HeldKeys.IsEmpty())
		{
			return MakeError(FString(TEXT("is a map, and the values give the same key twice")));
		}
		return MakeError(FString::Printf(TEXT("already holds the %s %s. To change an entry, call SetElements with the value under its key"), 
			HeldKeys.Num() == 1 ? TEXT("key") : TEXT("keys"), *FString::Join(HeldKeys, TEXT(", "))));
	}
	return FinishAdd(NewElements, Result, MoveTemp(AddedIndices));
}

TValueOrError<TArray<int32>, FString> AddSetElements(UObject* Object, FSetProperty* SetProperty, FPropertySetAccessor Accessor, const TSharedPtr<FJsonValue>& ValuesJson, int32 Index)
{
	FElementsFromJson NewElements(Object, SetProperty);
	if (TOptional<FString> Problem = NewElements.Convert(ValuesJson, TEXT("takes the elements to add as a JSON array, such as [1, 2]")))
	{
		return MakeError(MoveTemp(*Problem));
	}
	if (Index != INDEX_NONE)
	{
		return MakeError(FString(TEXT("is a set, which has no order, so elements are added with index -1")));
	}
	TArray<int32> AddedIndices;
	const EPropertyContainerAccessResult Result = Accessor.Add(NewElements.GetValues(), AddedIndices);
	return FinishAdd(NewElements, Result, MoveTemp(AddedIndices));
}

TValueOrError<TArray<int32>, FString> AddArrayElements(UObject* Object, FArrayProperty* ArrayProperty, FPropertyArrayAccessor Accessor, const TSharedPtr<FJsonValue>& ValuesJson, int32 Index)
{
	FElementsFromJson NewElements(Object, ArrayProperty);
	if (TOptional<FString> Problem = NewElements.Convert(ValuesJson, TEXT("takes the elements to add as a JSON array, such as [1, 2]")))
	{
		return MakeError(MoveTemp(*Problem));
	}
	const int32 NumBefore = Accessor.Num();
	TArray<int32> AddedIndices;
	const EPropertyContainerAccessResult Result = Accessor.Add(NewElements.GetValues(), Index, AddedIndices);
	if (Result == EPropertyContainerAccessResult::IndexOutOfRange)
	{
		return MakeError(FString::Printf(TEXT("has %d elements, so elements can be added at an index from 0 to %d, or at the end with -1, not at %d"), NumBefore, NumBefore, Index));
	}
	return FinishAdd(NewElements, Result, MoveTemp(AddedIndices));
}

TValueOrError<TArray<int32>, FString> AddElementsFromJson(UObject* Object, const PropertyPath::FResolved& Resolved, const TSharedPtr<FJsonValue>& ValuesJson, int32 Index)
{
	TValueOrError<FPropertyContainerBuildChangeNotifyFunc, FString> BuildChangeNotifyFunc = OpenResolvedContainer(Object, Resolved);
	if (BuildChangeNotifyFunc.HasError())
	{
		return MakeError(BuildChangeNotifyFunc.StealError());
	}

	if (FMapProperty* MapProperty = CastField<FMapProperty>(Resolved.LeafProperty))
	{
		return AddMapElements(Object, MapProperty, FPropertyMapAccessor(MapProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ValuesJson, Index);
	}
	if (FSetProperty* SetProperty = CastField<FSetProperty>(Resolved.LeafProperty))
	{
		return AddSetElements(Object, SetProperty, FPropertySetAccessor(SetProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ValuesJson, Index);
	}
	if (FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Resolved.LeafProperty))
	{
		return AddArrayElements(Object, ArrayProperty, FPropertyArrayAccessor(ArrayProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ValuesJson, Index);
	}
	checkNoEntry();
	return MakeError(FString(TEXT("is not an array, a set or a map")));
}

TValueOrError<void, FString> RemoveSetElements(UObject* Object, FSetProperty* SetProperty, FPropertySetAccessor Accessor, const TSharedPtr<FJsonValue>& ElementsJson)
{
	FElementsFromJson RemovedElements(Object, SetProperty);
	if (TOptional<FString> Problem = RemovedElements.Convert(ElementsJson,TEXT("is a set, so it takes the values of the elements to remove as a JSON array, such as [1, 2]")))
	{
		return MakeError(MoveTemp(*Problem));
	}
	RemovedElements.DiscardCreatedSubObjects();
	const EPropertyContainerAccessResult Result = Accessor.Remove(RemovedElements.GetValues());
	if (Result == EPropertyContainerAccessResult::ElementNotFound)
	{
		TArray<FString> MissingValues;
		for (const void* Value : RemovedElements.GetValues())
		{
			const TSharedPtr<FJsonValue> MissingJson = Accessor.Find(Value) == INDEX_NONE ? ToolsetJson::PropertyToJsonData(SetProperty->ElementProp, Value) : nullptr;
			if (MissingJson.IsValid())
			{
				MissingValues.Add(JsonToString(MissingJson.ToSharedRef()));
			}
		}
		if (!MissingValues.IsEmpty())
		{
			return MakeError(FString::Printf(TEXT("holds no element equal to %s"), *FString::Join(MissingValues, TEXT(", "))));
		}
	}
	if (Result != EPropertyContainerAccessResult::Success)
	{
		return MakeError(DescribeContainerEditRefusal(Result));
	}
	return MakeValue();
}

TValueOrError<void, FString> RemoveMapElements(const FMapProperty* MapProperty, void* MapMemory, FPropertyMapAccessor Accessor, const TSharedPtr<FJsonValue>& ElementsJson)
{
	const TCHAR* const ExpectedKeys = TEXT("is a map, so it takes the keys of the entries to remove as a JSON array, written as GetProperties writes them, such as [\"A\", \"B\"]");
	const TArray<TSharedPtr<FJsonValue>>* KeyValues = nullptr;
	if (!ElementsJson.IsValid() || !ElementsJson->TryGetArray(KeyValues))
	{
		return MakeError(FString(ExpectedKeys));
	}
	// A key is matched by the text it has in the JSON form of the map, the one naming GetProperties gives it.
	TArray<const void*> Keys;
	TArray<FString> MissingKeys;
	for (const TSharedPtr<FJsonValue>& KeyValue : *KeyValues)
	{
		FString KeyString;
		if (!KeyValue.IsValid() || !KeyValue->TryGetString(KeyString))
		{
			return MakeError(FString(ExpectedKeys));
		}
		if (const void* Key = FindMapKeyByJsonKey(MapProperty, MapMemory, KeyString))
		{
			Keys.Add(Key);
		}
		else
		{
			MissingKeys.AddUnique(KeyString);
		}
	}
	if (!MissingKeys.IsEmpty())
	{
		return MakeError(DescribeMissingMapKeys(MapProperty, MapMemory, MissingKeys));
	}

	const EPropertyContainerAccessResult Result = Accessor.Remove(Keys);
	if (Result != EPropertyContainerAccessResult::Success)
	{
		return MakeError(DescribeContainerEditRefusal(Result));
	}
	return MakeValue();
}

TValueOrError<void, FString> RemoveArrayElements(FPropertyArrayAccessor Accessor, const TSharedPtr<FJsonValue>& ElementsJson)
{
	const TCHAR* const ExpectedIndices = TEXT("is an array, so it takes the indices of the elements to remove as a JSON array of whole numbers, such as [0, 2]");
	const TArray<TSharedPtr<FJsonValue>>* IndexValues = nullptr;
	if (!ElementsJson.IsValid() || !ElementsJson->TryGetArray(IndexValues))
	{
		return MakeError(FString(ExpectedIndices));
	}
	TArray<int32> Indices;
	for (const TSharedPtr<FJsonValue>& IndexValue : *IndexValues)
	{
		double Number = 0.0;
		if (!IndexValue.IsValid() || IndexValue->Type != EJson::Number || !IndexValue->TryGetNumber(Number) || Number != FMath::FloorToDouble(Number) || Number < 0.0 || Number > MAX_int32)
		{
			return MakeError(FString(ExpectedIndices));
		}
		Indices.Add(static_cast<int32>(Number));
	}

	const int32 NumBefore = Accessor.Num();
	const EPropertyContainerAccessResult Result = Accessor.Remove(Indices);
	if (Result == EPropertyContainerAccessResult::IndexOutOfRange)
	{
		const int32* MissingIndex = Indices.FindByPredicate([NumBefore](int32 Index) { return Index >= NumBefore; });
		return MakeError(FString::Printf(TEXT("has %d elements, so it has no element at index %d. Elements of an array are removed by index, never by value"), NumBefore, MissingIndex ? *MissingIndex : INDEX_NONE));
	}
	if (Result != EPropertyContainerAccessResult::Success)
	{
		return MakeError(DescribeContainerEditRefusal(Result));
	}
	return MakeValue();
}

TValueOrError<void, FString> RemoveElementsFromJson(UObject* Object, const PropertyPath::FResolved& Resolved, const TSharedPtr<FJsonValue>& ElementsJson)
{
	TValueOrError<FPropertyContainerBuildChangeNotifyFunc, FString> BuildChangeNotifyFunc = OpenResolvedContainer(Object, Resolved);
	if (BuildChangeNotifyFunc.HasError())
	{
		return MakeError(BuildChangeNotifyFunc.StealError());
	}

	if (FSetProperty* SetProperty = CastField<FSetProperty>(Resolved.LeafProperty))
	{
		return RemoveSetElements(Object, SetProperty, FPropertySetAccessor(SetProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ElementsJson);
	}
	if (const FMapProperty* MapProperty = CastField<FMapProperty>(Resolved.LeafProperty))
	{
		return RemoveMapElements(MapProperty, Resolved.LeafAddress, FPropertyMapAccessor(MapProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ElementsJson);
	}
	if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Resolved.LeafProperty))
	{
		return RemoveArrayElements(FPropertyArrayAccessor(ArrayProperty, MakeContainerResolver(Object, Resolved), BuildChangeNotifyFunc.StealValue()), ElementsJson);
	}
	checkNoEntry();
	return MakeError(FString(TEXT("is not an array, a set or a map")));
}

}  // namespace UE::ToolsetRegistry::Internal
