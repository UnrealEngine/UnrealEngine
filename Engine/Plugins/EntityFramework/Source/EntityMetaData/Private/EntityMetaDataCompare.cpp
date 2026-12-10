// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataCompare.h"

#include "Algo/StableSort.h"
#include "EntityMetaDataStore.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

namespace Private
{
	struct FCompareContext
	{
		const FCompareOptions& Options;
		const FSoftObjectPath& EntityPath;
		TArray<FEntityMetaDataDiff>& Diffs;
	};

	static FString ExportValue(const FProperty* Property, const void* Value)
	{
		FString Text;
		Property->ExportTextItem_Direct(Text, Value, /*DefaultValue*/ nullptr, /*Parent*/ nullptr, PPF_None);
		return Text;
	}

	static void AddValueDiff(FCompareContext& Context, const FString& FieldPath, const FString& ReadValue, const FString& LoadedValue)
	{
		FEntityMetaDataDiff& Diff = Context.Diffs.AddDefaulted_GetRef();
		Diff.Kind = EEntityMetaDataDiffKind::StructValue;
		Diff.EntityPath = Context.EntityPath;
		Diff.Detail = FString::Printf(TEXT("%s: read %s, loaded %s"), *FieldPath, *ReadValue, *LoadedValue);
	}

	static void CompareStruct(const UScriptStruct* Struct, const void* Read, const void* Loaded, const FString& FieldPath, FCompareContext& Context);

	static void CompareValue(const FProperty* Property, const void* Read, const void* Loaded, const FString& FieldPath, FCompareContext& Context)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			CompareStruct(StructProperty->Struct, Read, Loaded, FieldPath, Context);
			return;
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper ReadArray(ArrayProperty, Read);
			FScriptArrayHelper LoadedArray(ArrayProperty, Loaded);
			if (ReadArray.Num() != LoadedArray.Num())
			{
				AddValueDiff(Context, FieldPath + TEXT(".Num"), FString::FromInt(ReadArray.Num()), FString::FromInt(LoadedArray.Num()));
				return;
			}
			for (int32 Index = 0; Index < ReadArray.Num(); ++Index)
			{
				CompareValue(ArrayProperty->Inner, ReadArray.GetRawPtr(Index), LoadedArray.GetRawPtr(Index), FString::Printf(TEXT("%s[%d]"), *FieldPath, Index), Context);
			}
			return;
		}

		if (const FFloatProperty* FloatProperty = CastField<FFloatProperty>(Property))
		{
			const float ReadValue = FloatProperty->GetPropertyValue(Read);
			const float LoadedValue = FloatProperty->GetPropertyValue(Loaded);
			if (!FMath::IsNearlyEqual(ReadValue, LoadedValue, static_cast<float>(Context.Options.Tolerance)))
			{
				AddValueDiff(Context, FieldPath, ExportValue(Property, Read), ExportValue(Property, Loaded));
			}
			return;
		}

		if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property))
		{
			if (!FMath::IsNearlyEqual(DoubleProperty->GetPropertyValue(Read), DoubleProperty->GetPropertyValue(Loaded), Context.Options.Tolerance))
			{
				AddValueDiff(Context, FieldPath, ExportValue(Property, Read), ExportValue(Property, Loaded));
			}
			return;
		}

		// Hard references by path: a read that left a reference unresolved holds null where the loaded object holds the object.
		// Soft references hold paths already and go through Identical.
		const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
		if (ObjectProperty && !Property->IsA<FSoftObjectProperty>())
		{
			const FSoftObjectPath ReadPath(ObjectProperty->GetObjectPropertyValue(Read));
			const FSoftObjectPath LoadedPath(ObjectProperty->GetObjectPropertyValue(Loaded));
			if (ReadPath != LoadedPath)
			{
				AddValueDiff(Context, FieldPath, ReadPath.IsNull() ? FString(TEXT("None")) : ReadPath.ToString(), LoadedPath.IsNull() ? FString(TEXT("None")) : LoadedPath.ToString());
			}
			return;
		}

		if (!Property->Identical(Read, Loaded, PPF_None))
		{
			AddValueDiff(Context, FieldPath, ExportValue(Property, Read), ExportValue(Property, Loaded));
		}
	}

	static void CompareStruct(const UScriptStruct* Struct, const void* Read, const void* Loaded, const FString& FieldPath, FCompareContext& Context)
	{
		// Rotations have two representations: compare the values, not the components
		if (Struct == TBaseStructure<FTransform>::Get())
		{
			const FTransform& ReadTransform = *static_cast<const FTransform*>(Read);
			const FTransform& LoadedTransform = *static_cast<const FTransform*>(Loaded);
			if (!ReadTransform.Equals(LoadedTransform, Context.Options.Tolerance))
			{
				AddValueDiff(Context, FieldPath, ReadTransform.ToString(), LoadedTransform.ToString());
			}
			return;
		}
		if (Struct == TBaseStructure<FQuat>::Get())
		{
			const FQuat& ReadQuat = *static_cast<const FQuat*>(Read);
			const FQuat& LoadedQuat = *static_cast<const FQuat*>(Loaded);
			if (!ReadQuat.Equals(LoadedQuat, Context.Options.Tolerance))
			{
				AddValueDiff(Context, FieldPath, ReadQuat.ToString(), LoadedQuat.ToString());
			}
			return;
		}

		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			const FProperty* Property = *It;
			for (int32 ArrayIndex = 0; ArrayIndex < Property->ArrayDim; ++ArrayIndex)
			{
				FString PropertyPath = FieldPath + TEXT(".") + Property->GetName();
				if (Property->ArrayDim > 1)
				{
					PropertyPath += FString::Printf(TEXT("[%d]"), ArrayIndex);
				}
				CompareValue(Property, Property->ContainerPtrToValuePtr<void>(Read, ArrayIndex), Property->ContainerPtrToValuePtr<void>(Loaded, ArrayIndex), PropertyPath, Context);
			}
		}
	}

	static FString FlagsToString(const FEntityRecord& Record)
	{
		FString Text;
		if (Record.bExternalPackage)
		{
			Text += TEXT("ExternalPackage ");
		}
		if (Record.bHasExternalChildren)
		{
			Text += TEXT("HasExternalChildren ");
		}
		Text.TrimEndInline();
		return Text.IsEmpty() ? FString(TEXT("none")) : Text;
	}

	static FString ParentToString(const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
	{
		const FEntityMetaDataId Parent = Store.GetParent(Id);
		return Parent.IsSet() ? Store.GetEntityPath(Parent).ToString() : FString(TEXT("none"));
	}

	/** Both sides of an entity's metadata of one struct. */
	struct FMetadataPair
	{
		const UScriptStruct* Struct = nullptr;
		FString StructPath;
		TArray<const void*> Read;
		TArray<const void*> Loaded;
	};

	static void CompareMetadata(const FEntityMetaDataStore& Read, FEntityMetaDataId ReadId, const FEntityMetaDataStore& Loaded, FEntityMetaDataId LoadedId, FCompareContext& Context)
	{
		TArray<FMetadataPair> Pairs;
		auto Collect = [&Pairs](const FEntityMetaDataStore& Store, FEntityMetaDataId Id, bool bRead)
		{
			for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
			{
				const UScriptStruct* Struct = Store.GetMetadataStruct(Ref);
				FMetadataPair* Found = Pairs.FindByPredicate([Struct](const FMetadataPair& Pair)
				{
					return Pair.Struct == Struct;
				});
				if (!Found)
				{
					Found = &Pairs.AddDefaulted_GetRef();
					Found->Struct = Struct;
					Found->StructPath = Struct->GetStructPathName().ToString();
				}
				(bRead ? Found->Read : Found->Loaded).Add(Store.GetMetadata(Ref));
			}
		};
		Collect(Read, ReadId, /*bRead*/ true);
		Collect(Loaded, LoadedId, /*bRead*/ false);
		Pairs.Sort([](const FMetadataPair& A, const FMetadataPair& B)
		{
			return A.StructPath.Compare(B.StructPath, ESearchCase::CaseSensitive) < 0;
		});

		for (const FMetadataPair& Pair : Pairs)
		{
			if (Pair.Read.Num() != Pair.Loaded.Num())
			{
				FEntityMetaDataDiff& Diff = Context.Diffs.AddDefaulted_GetRef();
				Diff.Kind = EEntityMetaDataDiffKind::StructCount;
				Diff.EntityPath = Context.EntityPath;
				Diff.Detail = FString::Printf(TEXT("%s: read %d, loaded %d"), *Pair.StructPath, Pair.Read.Num(), Pair.Loaded.Num());
			}

			// Metadata of the same struct comes in the order the components contributed them, on both sides
			const int32 NumCommon = FMath::Min(Pair.Read.Num(), Pair.Loaded.Num());
			for (int32 Index = 0; Index < NumCommon; ++Index)
			{
				const FString FieldPath = NumCommon > 1 ? FString::Printf(TEXT("%s[%d]"), *Pair.StructPath, Index) : Pair.StructPath;
				CompareStruct(Pair.Struct, Pair.Read[Index], Pair.Loaded[Index], FieldPath, Context);
			}

			// Unresolved references read as null on both sides: compare their paths
			auto JoinUnresolved = [&Pair](const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
			{
				TArray<FSoftObjectPath> Paths;
				Store.GetUnresolvedObjectPaths(Id, Pair.Struct, Paths);
				Paths.Sort(FSoftObjectPathLexicalLess());
				return FString::JoinBy(Paths, TEXT(", "), [](const FSoftObjectPath& Path) { return Path.ToString(); });
			};
			const FString ReadUnresolved = JoinUnresolved(Read, ReadId);
			const FString LoadedUnresolved = JoinUnresolved(Loaded, LoadedId);
			if (ReadUnresolved != LoadedUnresolved)
			{
				AddValueDiff(Context, Pair.StructPath + TEXT(" unresolved references"), ReadUnresolved, LoadedUnresolved);
			}
		}
	}

	static void AddRecordDiff(FCompareContext& Context, EEntityMetaDataDiffKind Kind, const FString& ReadValue, const FString& LoadedValue)
	{
		if (ReadValue != LoadedValue)
		{
			FEntityMetaDataDiff& Diff = Context.Diffs.AddDefaulted_GetRef();
			Diff.Kind = Kind;
			Diff.EntityPath = Context.EntityPath;
			Diff.Detail = FString::Printf(TEXT("read %s, loaded %s"), *ReadValue, *LoadedValue);
		}
	}
} // namespace Private

const TCHAR* LexToString(EEntityMetaDataDiffKind Kind)
{
	switch (Kind)
	{
	case EEntityMetaDataDiffKind::OnlyRead:
		return TEXT("OnlyRead");
	case EEntityMetaDataDiffKind::OnlyLoaded:
		return TEXT("OnlyLoaded");
	case EEntityMetaDataDiffKind::Parent:
		return TEXT("Parent");
	case EEntityMetaDataDiffKind::Package:
		return TEXT("Package");
	case EEntityMetaDataDiffKind::Class:
		return TEXT("Class");
	case EEntityMetaDataDiffKind::Flags:
		return TEXT("Flags");
	case EEntityMetaDataDiffKind::StructCount:
		return TEXT("StructCount");
	case EEntityMetaDataDiffKind::StructValue:
		return TEXT("StructValue");
	}
	return TEXT("Unknown");
}

void CompareStores(const FEntityMetaDataStore& Read, const FEntityMetaDataStore& Loaded, const FCompareOptions& Options, TArray<FEntityMetaDataDiff>& OutDiffs)
{
	OutDiffs.Reset();

	Read.ForEachEntity([&Read, &Loaded, &Options, &OutDiffs](FEntityMetaDataId ReadId)
	{
		const FSoftObjectPath& Path = Read.GetEntityPath(ReadId);
		Private::FCompareContext Context{ Options, Path, OutDiffs };

		const FEntityMetaDataId LoadedId = Loaded.FindEntity(Path);
		if (!LoadedId.IsSet())
		{
			FEntityMetaDataDiff& Diff = OutDiffs.AddDefaulted_GetRef();
			Diff.Kind = EEntityMetaDataDiffKind::OnlyRead;
			Diff.EntityPath = Path;
			Diff.Detail = FString::Printf(TEXT("class %s, package %s"), *Read.GetClassPath(ReadId).ToString(), *Read.GetPackageName(ReadId).ToString());
			return;
		}

		Private::AddRecordDiff(Context, EEntityMetaDataDiffKind::Parent, Private::ParentToString(Read, ReadId), Private::ParentToString(Loaded, LoadedId));
		Private::AddRecordDiff(Context, EEntityMetaDataDiffKind::Package, Read.GetPackageName(ReadId).ToString(), Loaded.GetPackageName(LoadedId).ToString());
		Private::AddRecordDiff(Context, EEntityMetaDataDiffKind::Class, Read.GetClassPath(ReadId).ToString(), Loaded.GetClassPath(LoadedId).ToString());
		Private::AddRecordDiff(Context, EEntityMetaDataDiffKind::Flags, Private::FlagsToString(Read.GetRecord(ReadId)), Private::FlagsToString(Loaded.GetRecord(LoadedId)));
		Private::CompareMetadata(Read, ReadId, Loaded, LoadedId, Context);
	});

	Loaded.ForEachEntity([&Read, &Loaded, &OutDiffs](FEntityMetaDataId LoadedId)
	{
		const FSoftObjectPath& Path = Loaded.GetEntityPath(LoadedId);
		if (!Read.FindEntity(Path).IsSet())
		{
			FEntityMetaDataDiff& Diff = OutDiffs.AddDefaulted_GetRef();
			Diff.Kind = EEntityMetaDataDiffKind::OnlyLoaded;
			Diff.EntityPath = Path;
			Diff.Detail = FString::Printf(TEXT("class %s, package %s"), *Loaded.GetClassPath(LoadedId).ToString(), *Loaded.GetPackageName(LoadedId).ToString());
		}
	});

	// Stable order: by entity, then by kind; diffs of one entity keep the order they were found in
	TArray<TPair<FString, int32>> SortKeys;
	SortKeys.Reserve(OutDiffs.Num());
	for (int32 Index = 0; Index < OutDiffs.Num(); ++Index)
	{
		SortKeys.Emplace(OutDiffs[Index].EntityPath.ToString(), Index);
	}
	Algo::StableSort(SortKeys, [&OutDiffs](const TPair<FString, int32>& A, const TPair<FString, int32>& B)
	{
		const int32 PathOrder = A.Key.Compare(B.Key, ESearchCase::CaseSensitive);
		return PathOrder != 0 ? PathOrder < 0 : OutDiffs[A.Value].Kind < OutDiffs[B.Value].Kind;
	});

	TArray<FEntityMetaDataDiff> Sorted;
	Sorted.Reserve(OutDiffs.Num());
	for (const TPair<FString, int32>& Key : SortKeys)
	{
		Sorted.Add(MoveTemp(OutDiffs[Key.Value]));
	}
	OutDiffs = MoveTemp(Sorted);
}

} // namespace UE::EntityMetaData
