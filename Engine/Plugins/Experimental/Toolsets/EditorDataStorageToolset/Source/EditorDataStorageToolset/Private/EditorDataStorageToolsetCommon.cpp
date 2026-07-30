// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDataStorageToolsetCommon.h"

#if !UE_BUILD_SHIPPING

#include "EditorDataStorageColumnSerializer.h"

#include "DataStorage/Features.h"
#include "DataStorage/Queries/Conditions.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Class.h"

namespace UE::Editor::DataStorage::Toolset
{

FString JsonToString(const TSharedPtr<FJsonObject>& Obj)
{
	FString Out;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Obj.ToSharedRef(), Writer);
	return Out;
}

FString JsonError(const FString& Msg)
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
	Obj->SetStringField(TEXT("error"), Msg);
	return JsonToString(Obj);
}

const TCHAR* LexTableType(ETableType Type)
{
	switch (Type)
	{
	case ETableType::Declared:   return TEXT("Declared");
	case ETableType::Derivative: return TEXT("Derivative");
	case ETableType::Variant:    return TEXT("Variant");
	case ETableType::Relation:   return TEXT("Relation");
	default:                     return TEXT("Invalid");
	}
}

FString HandleToStr(uint64 Handle)
{
	return FString::Printf(TEXT("%llu"), Handle);
}

RowHandle ParseRowHandle(const FString& Str)
{
	return static_cast<RowHandle>(FCString::Strtoui64(*Str, nullptr, 10));
}

ICoreProvider* GetCoreProvider()
{
	return GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
}

IUiProvider* GetUiProvider()
{
	return GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
}

FEditorDataStorageColumnSerializer& GetSerializer()
{
	static FEditorDataStorageColumnSerializer Singleton;
	return Singleton;
}

TSharedPtr<FJsonObject> MakeColumnDataEntry(
	const UScriptStruct& ColType,
	void* ColData,
	FEditorDataStorageColumnSerializer& Serializer)
{
	TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("typePath"), ColType.GetPathName());
	TSharedPtr<FJsonValue> DataVal = Serializer.SerializeColumn(&ColType, ColData);
	Entry->SetField(TEXT("data"), DataVal.IsValid() ? DataVal : MakeShared<FJsonValueNull>());
	return Entry;
}

TSharedPtr<FJsonValue> SerializeConditions(const Queries::FConditions* Conds)
{
	if (!Conds)
	{
		return MakeShared<FJsonValueNull>();
	}

	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	FString Expression;
	Conds->AppendToString(Expression);
	Obj->SetStringField(TEXT("expression"), Expression);

	// Dedupe referenced columns by type path.
	TArray<TSharedPtr<FJsonValue>> ColArr;
	TSet<FString> SeenPaths;
	for (const TWeakObjectPtr<const UScriptStruct>& WeakCol : Conds->GetColumns())
	{
		const UScriptStruct* ColStruct = WeakCol.Get();
		if (!ColStruct)
		{
			continue;
		}
		const FString TypePath = ColStruct->GetPathName();
		bool bAlreadyIn = false;
		SeenPaths.Add(TypePath, &bAlreadyIn);
		if (!bAlreadyIn)
		{
			ColArr.Add(MakeShared<FJsonValueString>(TypePath));
		}
	}
	Obj->SetArrayField(TEXT("referencedColumns"), ColArr);

	Obj->SetNumberField(TEXT("minMatchRequired"), Conds->MinimumColumnMatchRequired());

	return MakeShared<FJsonValueObject>(Obj);
}

void SetPaginationFields(FJsonObject& Root, int32 Total, int32 Offset, int32 Limit)
{
	Root.SetNumberField(TEXT("total"), Total);
	Root.SetNumberField(TEXT("offset"), Offset);
	Root.SetNumberField(TEXT("limit"), Limit);
}

FScopedQuery::~FScopedQuery()
{
	if (Storage && Handle != InvalidQueryHandle)
	{
		Storage->UnregisterQuery(Handle);
	}
}

bool ResolveHierarchy(
	const FString& Name,
	const FString& RowStr,
	FHierarchyArgs& Out,
	FString& OutError)
{
	Out.Storage = GetCoreProvider();
	if (!Out.Storage)
	{
		OutError = TEXT("TEDS not available");
		return false;
	}

	Out.Handle = Out.Storage->FindHierarchyByName(FName(*Name));
	if (!Out.Storage->IsValidHierarchyHandle(Out.Handle))
	{
		OutError = FString::Printf(TEXT("Hierarchy not found: %s"), *Name);
		return false;
	}

	Out.Row = ParseRowHandle(RowStr);
	if (!Out.Storage->IsRowAvailable(Out.Row))
	{
		OutError = FString::Printf(TEXT("Row not found: %s"), *RowStr);
		return false;
	}

	return true;
}

} // namespace UE::Editor::DataStorage::Toolset

#endif // !UE_BUILD_SHIPPING
