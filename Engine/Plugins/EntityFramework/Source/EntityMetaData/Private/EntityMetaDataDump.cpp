// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataDump.h"

#include "Algo/StableSort.h"
#include "EntityMetaDataStore.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "UObject/PropertyPortFlags.h"

namespace UE::EntityMetaData
{

void DumpStore(const FEntityMetaDataStore& Store, FStringView Title, FStringBuilderBase& Out)
{
	struct FEntityEntry
	{
		FString Path;
		FEntityMetaDataId Id;
	};
	TArray<FEntityEntry> Entities;
	Entities.Reserve(Store.Num());
	TMap<FName, int32> EntitiesByPackage;
	Store.ForEachEntity([&Store, &Entities, &EntitiesByPackage](FEntityMetaDataId Id)
	{
		Entities.Add(FEntityEntry{ Store.GetEntityPath(Id).ToString(), Id });
		++EntitiesByPackage.FindOrAdd(Store.GetPackageName(Id));
	});
	Entities.Sort([](const FEntityEntry& A, const FEntityEntry& B)
	{
		return A.Path.Compare(B.Path, ESearchCase::CaseSensitive) < 0;
	});
	EntitiesByPackage.KeySort([](FName A, FName B)
	{
		return A.ToString().Compare(B.ToString(), ESearchCase::CaseSensitive) < 0;
	});

	Out << TEXT("# Entity metadata: ") << Title << TEXT('\n');
	Out.Appendf(TEXT("# %d entities, %d roots, %d metadata structs\n"), Store.Num(), Store.NumRoots(), Store.NumMetadataStructs());

	Out.Appendf(TEXT("# Packages (%d):\n"), EntitiesByPackage.Num());
	for (const TPair<FName, int32>& Pair : EntitiesByPackage)
	{
		Out << TEXT("#   ") << Pair.Key;
		Out.Appendf(TEXT(": %d entities, %s\n"), Pair.Value, Store.WasPackageGatheredLive(Pair.Key) ? TEXT("gathered live") : TEXT("read from disk"));
	}

	TArray<TPair<FString, int32>> StructCounts;
	for (const FMetadataPool& Pool : Store.GetMetadataPools())
	{
		if (Pool.Count > 0)
		{
			StructCounts.Emplace(Pool.Struct->GetStructPathName().ToString(), Pool.Count);
		}
	}
	StructCounts.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B)
	{
		return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
	});
	Out.Appendf(TEXT("# Metadata per struct (%d):\n"), StructCounts.Num());
	for (const TPair<FString, int32>& Pair : StructCounts)
	{
		Out << TEXT("#   ") << Pair.Key;
		Out.Appendf(TEXT(": %d\n"), Pair.Value);
	}

	for (const FEntityEntry& Entry : Entities)
	{
		const FEntityRecord& Record = Store.GetRecord(Entry.Id);
		const FEntityMetaDataId Parent = Store.GetParent(Entry.Id);
		const FTopLevelAssetPath& ClassPath = Store.GetClassPath(Entry.Id);

		Out << TEXT('\n') << Entry.Path << TEXT('\n');
		Out << TEXT("  Parent: ") << (Parent.IsSet() ? Store.GetEntityPath(Parent).ToString() : FString(TEXT("none"))) << TEXT('\n');
		Out << TEXT("  Package: ") << Store.GetPackageName(Entry.Id) << TEXT('\n');
		Out << TEXT("  Class: ") << (ClassPath.IsNull() ? FString(TEXT("unknown")) : ClassPath.ToString()) << TEXT('\n');
		Out << TEXT("  Flags:");
		if (!Record.bExternalPackage && !Record.bHasExternalChildren)
		{
			Out << TEXT(" none");
		}
		if (Record.bExternalPackage)
		{
			Out << TEXT(" ExternalPackage");
		}
		if (Record.bHasExternalChildren)
		{
			Out << TEXT(" HasExternalChildren");
		}
		Out << TEXT('\n');

		// By struct path; metadata of the same struct keeps its order
		struct FMetadataEntry
		{
			FString StructPath;
			FMetadataRef Ref;
		};
		TArray<FMetadataEntry> Metadata;
		for (const FMetadataRef& Ref : Store.GetMetadataRefs(Entry.Id))
		{
			Metadata.Add(FMetadataEntry{ Store.GetMetadataStruct(Ref)->GetStructPathName().ToString(), Ref });
		}
		Algo::StableSort(Metadata, [](const FMetadataEntry& A, const FMetadataEntry& B)
		{
			return A.StructPath.Compare(B.StructPath, ESearchCase::CaseSensitive) < 0;
		});

		for (int32 MetadataIdx = 0; MetadataIdx < Metadata.Num(); ++MetadataIdx)
		{
			const FMetadataEntry& MetadataStruct = Metadata[MetadataIdx];
			const UScriptStruct* Struct = Store.GetMetadataStruct(MetadataStruct.Ref);
			FString Text;
			Struct->ExportText(Text, Store.GetMetadata(MetadataStruct.Ref), /*Defaults*/ nullptr, /*OwnerObject*/ nullptr, PPF_None, /*ExportRootScope*/ nullptr);
			Out << TEXT("  Metadata ") << MetadataStruct.StructPath << TEXT(": ") << Text << TEXT('\n');

			// Unresolved references are kept per struct: list them once, after the last value of that struct
			const bool bLastOfStruct = MetadataIdx + 1 == Metadata.Num() || Metadata[MetadataIdx + 1].StructPath != MetadataStruct.StructPath;
			if (bLastOfStruct)
			{
				TArray<FSoftObjectPath> Unresolved;
				Store.GetUnresolvedObjectPaths(Entry.Id, Struct, Unresolved);
				Unresolved.Sort(FSoftObjectPathLexicalLess());
				for (const FSoftObjectPath& Path : Unresolved)
				{
					Out << TEXT("  Unresolved reference in ") << MetadataStruct.StructPath << TEXT(": ") << Path.ToString() << TEXT('\n');
				}
			}
		}
	}
}

FString WriteDumpFile(FStringView Name, FStringView Text)
{
	const FString FileName = FPaths::MakeValidFileName(FString::Printf(TEXT("%.*s_%s"), Name.Len(), Name.GetData(), *FDateTime::Now().ToString(TEXT("%Y.%m.%d-%H.%M.%S.%s"))));
	const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EntityMetaData") / FileName + TEXT(".txt"));
	if (!FFileHelper::SaveStringToFile(Text, *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return FString();
	}
	return Filename;
}

} // namespace UE::EntityMetaData
