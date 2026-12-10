// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Everything composing decided for a store, as lines (Tests::DescribeComposedStore), and the difference of two such descriptions: what the
 * tests comparing an incremental compose with a full one compare. Compiled only with the automation tests.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/Read/EntityMetaDataComposedStoreDescription.h"

#include "EntityMetaDataStore.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Misc/StringBuilder.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "StructUtils/InstancedStruct.h"

namespace UE::EntityMetaData
{

void Tests::DescribeComposedStore(const FEntityMetaDataStore& InStore, UEntityClassMetaData* InClassMetaData, TMap<FString, FString>& OutLines)
{
	OutLines.Reset();
	auto ExportRecord = [](const FEntityMetaDataComposedRecord* Record)
	{
		FString Text(TEXT("<none>"));
		if (Record != nullptr)
		{
			Text.Reset();
			// Every field of a composed record is Transient (never saved): without PPF_IncludeTransient, ExportText would export none of them
			FEntityMetaDataComposedRecord::StaticStruct()->ExportText(Text, Record, nullptr, nullptr, PPF_IncludeTransient, nullptr);
			// Not a property, so ExportText leaves it out
			Text += FString::Printf(TEXT(" issues=%s"), *LexToString(Record->Issues));
		}
		return Text;
	};
	auto DescribeResult = [](const Read::FReadResult& Result, const FString& Value)
	{
		TStringBuilder<256> Line;
		Line << LexToString(Result.Status) << TEXT(" (") << LexToString(Result.Issues) << TEXT(")");
		for (const FString& Field : Result.GetStaleEntryTexts())
		{
			Line << TEXT(" stale:") << Field;
		}
		for (const FEntityMetaDataRecordPath& Field : Result.UnavailableFields)
		{
			Line << TEXT(" unavailable:") << Field.ToString();
		}
		if (Result.HasOutput())
		{
			Line << TEXT(" ") << Value;
		}
		return FString(Line.ToString());
	};

	// The records' values and the reads below hold the metadata in use until the last line is written
	const FMetaDataUseScope UseScope;

	// Every record, the ones loading does not create included, which no resolved walk reaches
	InStore.ForEachEntity([&InStore, &OutLines, &ExportRecord](FEntityMetaDataId Id)
	{
		OutLines.Add(TEXT("record ") + InStore.GetEntityPath(Id).ToString(), FString::Printf(TEXT("issues %s | %s"), *LexToString(InStore.GetEntityIssues(Id)), *ExportRecord(InStore.FindComposedRecord(Id))));
	});

	// Every resolved entity, template-only ones included, with what the readers give: the nodes of a resolved entity tree of the store, read
	// through the node readers
	Read::FResolvedEntityTree Tree(InStore, InClassMetaData);
	Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
	Tree.ForEachDepthFirst([&Tree, &OutLines, &ExportRecord, &DescribeResult](Read::FResolvedEntityId Node, int32 Depth)
	{
		TStringBuilder<1024> Line;
		Line << TEXT("issues ") << LexToString(Read::GetResolvedEntityIssues(Tree, Node));
		FTransform World;
		const Read::FReadResult WorldResult = Read::BuildWorldTransform(Tree, Node, World);
		Line << TEXT(" | world ") << DescribeResult(WorldResult, World.ToString());
		FSoftObjectPath MeshPath;
		const Read::FReadResult MeshResult = Read::GetMeshAssetPath(Tree, Node, MeshPath);
		Line << TEXT(" | mesh ") << DescribeResult(MeshResult, MeshPath.ToString());
		// The metadata struct of every registered component reader, read from the entity's composed record
		const FEntityMetaDataComposedRecord* Composed = Read::FindComposedRecord(Tree, Node);
		Read::ForEachComponentReader([&Line, Composed](const Read::FComponentReader& Reader)
		{
			Line << TEXT(" | ") << Reader.Name << TEXT(" ");
			const UScriptStruct* Struct = Reader.GetValuesStruct ? Reader.GetValuesStruct() : nullptr;
			FInstancedStruct Values;
			if (Struct != nullptr)
			{
				Values.InitializeAs(Struct);
			}
			TArray<FName> StaleSources;
			if (Composed == nullptr || Struct == nullptr || Reader.FindComponent(*Composed) == nullptr || !Reader.Read(*Composed, Values.GetMutableMemory(), &StaleSources))
			{
				Line << TEXT("none");
				return;
			}
			FString Text;
			Struct->ExportText(Text, Values.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
			Line << Text;
			for (const FName Source : StaleSources)
			{
				Line << TEXT(" stale:") << Source;
			}
		});
		TArray<TPair<FName, FTopLevelAssetPath>> Components;
		const Read::FReadResult ComponentsResult = Read::GetComponentClasses(Tree, Node, Components);
		TStringBuilder<256> ComponentsText;
		for (const TPair<FName, FTopLevelAssetPath>& Component : Components)
		{
			ComponentsText << Component.Key << TEXT("=") << Component.Value.ToString() << TEXT(" ");
		}
		Line << TEXT(" | components ") << DescribeResult(ComponentsResult, ComponentsText.ToString());
		TArray<Read::FResolvedEntityId> Children;
		const Read::FReadResult ChildrenResult = Read::ReadResolvedChildren(Tree, Node, Children);
		TStringBuilder<256> ChildrenText;
		for (const Read::FResolvedEntityId Child : Children)
		{
			ChildrenText << Tree.GetName(Child) << (Tree.HasStoreEntity(Child) ? TEXT(" ") : TEXT("(template) "));
		}
		Line << TEXT(" | children ") << DescribeResult(ChildrenResult, ChildrenText.ToString());
		if (!Tree.HasStoreEntity(Node))
		{
			Line << TEXT(" | record ") << ExportRecord(Read::FindComposedRecord(Tree, Node));
		}
		OutLines.Add(TEXT("resolved ") + Tree.GetPath(Node).ToString(), Line.ToString());
	});
}

void Tests::DiffComposedStoreDescriptions(const TMap<FString, FString>& InA, const TMap<FString, FString>& InB, TArray<FString>& OutDiffs)
{
	OutDiffs.Reset();
	for (const TPair<FString, FString>& Pair : InA)
	{
		const FString* Other = InB.Find(Pair.Key);
		if (Other == nullptr)
		{
			OutDiffs.Add(FString::Printf(TEXT("%s: only in the first: %s"), *Pair.Key, *Pair.Value));
		}
		else if (*Other != Pair.Value)
		{
			OutDiffs.Add(FString::Printf(TEXT("%s: %s <> %s"), *Pair.Key, *Pair.Value, **Other));
		}
	}
	for (const TPair<FString, FString>& Pair : InB)
	{
		if (!InA.Contains(Pair.Key))
		{
			OutDiffs.Add(FString::Printf(TEXT("%s: only in the second: %s"), *Pair.Key, *Pair.Value));
		}
	}
	OutDiffs.Sort();
}

} // namespace UE::EntityMetaData

#endif // WITH_DEV_AUTOMATION_TESTS
