// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Read/EntityMetaDataInheritanceLevelsReport.h"

#include "EntityClassMetaData.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "EntityMetaDataLog.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataReadersPrivate.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataInheritanceLevelsReportPrivate.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "MetaData/Compose/EntityMetaDataComposeLevelReport.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "Read/EntityMetaDataNodeReadersPrivate.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

/**
 * Fills InOutLevel from the node InId of InLevelStore. The node is either the entity's own record (InPrefabClass null) or the template entity of a
 * prefab (InPrefabClass set, and InLevelStore is that prefab's template store).
 *
 * The level's record is folded again the way compose folded it (Compose::Private::ComposeRecord, with compose's inputs: the node's chain and
 * levels, MakeInheritanceChain and MakePrefabLevels), and InOutLevel keeps what that fold read of the level (Compose::FComposeLevelReport): the
 * component operations and what was decided for each component, with the values it wrote.
 */
static void FillLevel(const FEntityMetaDataStore& InLevelStore, FEntityMetaDataId InId, const FEntityClassMetaData* InPrefabClass, UEntityClassMetaData* InClassMetaData, Read::FEntityInheritanceLevelsReport::FLevel& InOutLevel)
{
	const FEntityRecord& Record = InLevelStore.GetRecord(InId);
	InOutLevel.Kind = InPrefabClass != nullptr ? Read::EInheritanceLevelKind::Prefab : Read::EInheritanceLevelKind::Instance;
	InOutLevel.ObjectPath = Record.Path;
	InOutLevel.PackageName = InPrefabClass != nullptr ? InPrefabClass->PackageName : InLevelStore.GetPackageName(InId);
	InOutLevel.DisplayName = InPrefabClass != nullptr ? FName(*FPackageName::GetShortName(InPrefabClass->PackageName)) : Record.Name;
	InOutLevel.Issues = InLevelStore.GetEntityIssues(InId);

	// A level without a record keeps Composed unset (FLevel::HasRecord)
	const FEntityMetaDataSavedRecord* LevelRecord = InLevelStore.FindMetadata<FEntityMetaDataSavedRecord>(InId);
	if (LevelRecord == nullptr)
	{
		return;
	}
	InOutLevel.bCreatedAtThisLevel = LevelRecord->bCreatedAtThisLevel;

	Compose::FComposeLevelReport Report;
	Compose::Private::FClassLoadResultCache ClassLoadResults;
	ClassLoadResults.ClassMetaData = InClassMetaData;
	bool bBaseUnavailable = false;
	const Compose::Private::FPrefabInheritanceChain TemplateEntityChain = Compose::Private::MakeInheritanceChain(InLevelStore, InId, InClassMetaData);
	const Compose::Private::FPrefabLevels NodeLevels = Compose::Private::MakePrefabLevels(TemplateEntityChain, InClassMetaData);
	Compose::Private::ComposeRecord(TemplateEntityChain, NodeLevels, *LevelRecord, InClassMetaData, ClassLoadResults, InOutLevel.Composed.Emplace(), bBaseUnavailable, &Report);
	InOutLevel.bComponentOperationsRead = Report.bDeltaRead;

	for (const TPair<FName, EOverriddenPropertyOperation>& Operation : Report.Operations)
	{
		if (Operation.Value == EOverriddenPropertyOperation::Remove)
		{
			// Apart from Components: a component the level adds can take the name it removes (FLevel::ComponentRemovals)
			InOutLevel.ComponentRemovals.AddUnique(Operation.Key);
			continue;
		}
		// The fold's report is keyed by the name compose gave the component: the entry whose saved name is the operation's
		const TPair<FName, Compose::FComposeLevelReport::FComponent>* ComponentReport = nullptr;
		for (const TPair<FName, Compose::FComposeLevelReport::FComponent>& Pair : Report.Components)
		{
			if (Pair.Value.SavedName == Operation.Key)
			{
				ComponentReport = &Pair;
				break;
			}
		}
		if (ComponentReport == nullptr)
		{
			// Defensive: compose reports every component an operation names; one it did not report is kept, marked unreadable
			Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Entry = InOutLevel.Components.Add(Operation.Key);
			Entry.SavedName = Operation.Key;
			Entry.Operation = Operation.Value;
			Entry.bUnreadable = true;
			continue;
		}
		InOutLevel.Components.Add(ComponentReport->Key, ComponentReport->Value);
	}
}

/**
 * Adds to InOut the class defaults of each component of InRecord that InOut has no entry for yet: the defaults level of the component's class
 * (Record::GetDefaultsLevel). A component whose class is not in memory, or has no generated structs, gets no entry.
 */
static void AddClassDefaults(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataComposedRecord& InOut)
{
	for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : InRecord.Components)
	{
		if (InOut.Components.Contains(Pair.Key) || Pair.Value.Class == nullptr)
		{
			continue;
		}
		const Record::FComponentLevel* Defaults = Record::GetDefaultsLevel(*Pair.Value.Class);
		if (Defaults == nullptr || !Defaults->Header.IsSet())
		{
			continue;
		}
		FEntityMetaDataComposedComponent& Entry = InOut.Components.Add(Pair.Key);
		Entry.ClassPath = Pair.Value.ClassPath;
		Entry.Class = Pair.Value.Class;
		Entry.Header = Defaults->Header;
		Entry.Payload = Defaults->Payload;
	}
}

bool Read::GetEntityLevelsReport(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const FSoftObjectPath& InEntityPath, UEntityClassMetaData* InClassMetaData, FEntityInheritanceLevelsReport& Out)
{
	check(IsInGameThread());
	// Classes and generated structs stay alive while the levels are read
	const FMetaDataUseScope UseScope;
	const FEntityMetaDataStore& Store = InEntityChain.GetStore();
	Out = FEntityInheritanceLevelsReport();
	Out.EntityPath = InEntityPath;
	if (InEntityChain.HasStoreEntity())
	{
		// Before the store's first compose the entity has no composed value yet (asked without the readers' ensure)
		if (Store.HasSavedRecord(InEntityChain.StoreEntityId) && Store.FindComposedRecordIfComposed(InEntityChain.StoreEntityId) == nullptr)
		{
			return false;
		}
	}

	Out.EntityReadResult = Read::Private::GetEntityReadResult(InEntityChain, InClassMetaData);
	if (const FEntityMetaDataComposedRecord* Composed = FindComposedRecord(InEntityChain, InClassMetaData))
	{
		Out.Composed = *Composed;
		for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Composed->Components)
		{
			Out.ComponentReadResults.Add(Pair.Key, Read::Private::GetComponentReadResult(InEntityChain, InClassMetaData, Pair.Key));
		}
	}

	// The raw union keeps a name a nearer level added a component of again; loading creates that component, also when compose could not
	// resolve it (an uncomposed component: re-added, not removed)
	Read::Private::FComposedRemovedSubObjects Removed;
	Read::Private::GetComposedRemovedSubObjects(InEntityChain, InClassMetaData, Removed);
	Out.RemovedComponents = MoveTemp(Removed.ComponentNames);
	const FEntityMetaDataComposedRecord& ComposedRecord = Out.GetComposedOrEmpty();
	Out.RemovedComponents.RemoveAll([&ComposedRecord](FName Name)
	{
		return ComposedRecord.Components.Contains(Name) || ComposedRecord.UncomposedComponents.ContainsByPredicate([Name](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == Name; });
	});

	if (InEntityChain.HasStoreEntity())
	{
		FillLevel(Store, InEntityChain.StoreEntityId, nullptr, InClassMetaData, Out.Levels.AddDefaulted_GetRef());
	}
	const Compose::Private::FPrefabLevels EntityLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	for (const Compose::Private::FPrefabLevel& Level : EntityLevels.Levels)
	{
		FillLevel(Level.PrefabMetaData->Templates, Level.TemplateEntityId, Level.PrefabMetaData, InClassMetaData, Out.Levels.AddDefaulted_GetRef());
	}

	Out.ClassPath = Private::GetEntityClassPath(InEntityChain, InClassMetaData);
	Out.bClassAvailable = !Out.ClassPath.IsNull() && Generated::FindClassOfPath(FSoftClassPath(Out.ClassPath.ToString())) != nullptr;
	AddClassDefaults(Out.GetComposedOrEmpty(), Out.ClassDefaults);
	for (const FEntityInheritanceLevelsReport::FLevel& Level : Out.Levels)
	{
		if (Level.HasRecord())
		{
			AddClassDefaults(*Level.Composed, Out.ClassDefaults);
		}
	}
	return Out.Composed.IsSet();
}

const void* Read::FindPayloadFieldValue(const FEntityMetaDataComposedComponent& InComponent, const FEntityMetaDataRecordPath& InPath, const FProperty*& OutField)
{
	OutField = nullptr;
	const UStruct* Type = InComponent.Payload.GetScriptStruct();
	const void* Value = InComponent.Payload.GetMemory();
	const FEntityMetaDataRecordPath& RecordPath = InPath;
	for (int32 Index = 0; Index < RecordPath.Num(); ++Index)
	{
		const FProperty* Field = Type != nullptr && Value != nullptr ? RecordPath[Index].FindFieldIn(*Type) : nullptr;
		if (Field == nullptr)
		{
			OutField = nullptr;
			return nullptr;
		}
		Value = Field->ContainerPtrToValuePtr<void>(Value);
		OutField = Field;
		const FStructProperty* StructField = CastField<FStructProperty>(Field);
		Type = StructField != nullptr ? StructField->Struct.Get() : nullptr;
	}
	return OutField != nullptr ? Value : nullptr;
}

bool Read::GetEntityLevelsReport(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FEntityInheritanceLevelsReport& Out)
{
	check(IsInGameThread());
	Out = FEntityInheritanceLevelsReport();
	const FMetaDataUseScope UseScope;
	Compose::Private::FPrefabInheritanceChain Chain;
	return Private::MakeNodeChain(InTree, InNode, Chain) && GetEntityLevelsReport(Chain, InTree.GetPath(InNode), InTree.GetClassMetaData(), Out);
}

bool Read::GetEntityLevelsReport(const FEntityMetaDataStore& InStore, FEntityMetaDataId InStoreEntityId, UEntityClassMetaData* InClassMetaData, FEntityInheritanceLevelsReport& Out)
{
	check(IsInGameThread());
	Out = FEntityInheritanceLevelsReport();
	if (!InStore.IsValid(InStoreEntityId))
	{
		return false;
	}
	const FMetaDataUseScope UseScope;
	const Compose::Private::FPrefabInheritanceChain Chain = Compose::Private::MakeInheritanceChain(InStore, InStoreEntityId, InClassMetaData);
	return GetEntityLevelsReport(Chain, InStore.GetEntityPath(InStoreEntityId), InClassMetaData, Out);
}

void Read::GetRemovedChildEntities(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<FRemovedChild>& OutRemoved)
{
	check(IsInGameThread());
	OutRemoved.Reset();
	const FMetaDataUseScope UseScope;
	const FEntityMetaDataStore& Store = InEntityChain.GetStore();

	// The removals of each level, nearest first: the entity's own record, then each prefab level's template node; each level's removals
	// are its record's and LevelRemovals (the entity's own removal placeholders' children; a prefab level's FPrefabLevel::RemovedEntities:
	// an owner that saves its owned entities in their own packages records only placeholders)
	TArray<FRemovedChild> Candidates;
	auto AddRemovals = [&Candidates](const FEntityMetaDataSavedRecord* Record, TConstArrayView<FName> LevelRemovals, FName LevelDisplayName, const FSoftObjectPath& LevelObjectPath)
	{
		auto Add = [&Candidates, LevelDisplayName, &LevelObjectPath](FName Name)
		{
			if (!Candidates.ContainsByPredicate([Name](const FRemovedChild& Candidate) { return Candidate.Name == Name; }))
			{
				Candidates.Add({ Name, LevelDisplayName, LevelObjectPath });
			}
		};
		if (Record != nullptr)
		{
			for (const FName Name : Record->Decoded.RemovedEntities)
			{
				Add(Name);
			}
		}
		for (const FName Name : LevelRemovals)
		{
			Add(Name);
		}
	};
	if (InEntityChain.HasStoreEntity())
	{
		const FEntityRecord& Record = Store.GetRecord(InEntityChain.StoreEntityId);
		TArray<FName> PlaceholderRemovals;
		Compose::Private::GetOwnRemovalPlaceholderEntities(InEntityChain, InClassMetaData, PlaceholderRemovals);
		AddRemovals(Store.FindMetadata<FEntityMetaDataSavedRecord>(InEntityChain.StoreEntityId), PlaceholderRemovals, Record.Name, Record.Path);
	}
	const Compose::Private::FPrefabLevels EntityLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	const TConstArrayView<Compose::Private::FPrefabLevel> PrefabLevels = EntityLevels.Levels;
	// A level that saved its owned entities array whole (the entity's own record, or a prefab level's FPrefabLevel::bOwnedEntitiesWhole) cuts
	// every child of the farther levels it does not have, as loading takes its array as saved: the farther levels' children and removals are
	// that level's removals. Example: a prefab P_Garage whose template holds GarageTruck, an instance of a prefab P_Truck with a child Kept
	// overridden whole in P_Garage; P_Truck gains a child Added: GarageTruck's Added is removed at P_Garage, not at any P_Truck level
	auto CutFartherLevels = [&Candidates, PrefabLevels](int32 InFirstFartherLevel, FName InLevelDisplayName, const FSoftObjectPath& InLevelObjectPath)
	{
		auto Add = [&Candidates, InLevelDisplayName, &InLevelObjectPath](FName Name)
		{
			if (!Candidates.ContainsByPredicate([Name](const FRemovedChild& Candidate) { return Candidate.Name == Name; }))
			{
				Candidates.Add({ Name, InLevelDisplayName, InLevelObjectPath });
			}
		};
		for (int32 Index = InFirstFartherLevel; Index < PrefabLevels.Num(); ++Index)
		{
			const Compose::Private::FPrefabLevel& Farther = PrefabLevels[Index];
			const FEntityMetaDataStore& Templates = Farther.PrefabMetaData->Templates;
			Templates.ForEachChild(Farther.TemplateEntityId, [&Templates, &Add](FEntityMetaDataId Child)
			{
				Add(Templates.GetRecord(Child).Name);
			});
			if (const FEntityMetaDataSavedRecord* Record = Templates.FindMetadata<FEntityMetaDataSavedRecord>(Farther.TemplateEntityId))
			{
				for (const FName Name : Record->Decoded.RemovedEntities)
				{
					Add(Name);
				}
			}
			for (const FName Name : Farther.RemovedEntities)
			{
				Add(Name);
			}
		}
	};
	const FEntityMetaDataSavedRecord* OwnRecord = InEntityChain.HasStoreEntity() ? Store.FindMetadata<FEntityMetaDataSavedRecord>(InEntityChain.StoreEntityId) : nullptr;
	if (OwnRecord != nullptr && OwnRecord->Decoded.bOwnedEntitiesWhole)
	{
		const FEntityRecord& Record = Store.GetRecord(InEntityChain.StoreEntityId);
		CutFartherLevels(0, Record.Name, Record.Path);
	}
	else
	{
		for (int32 Index = 0; Index < PrefabLevels.Num(); ++Index)
		{
			const Compose::Private::FPrefabLevel& Level = PrefabLevels[Index];
			const FEntityMetaDataStore& Templates = Level.PrefabMetaData->Templates;
			const FName LevelDisplayName(*FPackageName::GetShortName(Level.PrefabMetaData->PackageName));
			AddRemovals(Templates.FindMetadata<FEntityMetaDataSavedRecord>(Level.TemplateEntityId), Level.RemovedEntities, LevelDisplayName, Templates.GetRecord(Level.TemplateEntityId).Path);
			if (Level.bOwnedEntitiesWhole)
			{
				CutFartherLevels(Index + 1, LevelDisplayName, Templates.GetRecord(Level.TemplateEntityId).Path);
				break;
			}
		}
	}
	if (Candidates.IsEmpty())
	{
		return;
	}

	// A child a nearer level adds again is created: only the names loading does not create are removed
	TArray<Compose::Private::FPrefabInheritanceChain> Children;
	GetResolvedChildren(InEntityChain, InClassMetaData, Children);
	for (FRemovedChild& Candidate : Candidates)
	{
		if (!Children.ContainsByPredicate([&Candidate](const Compose::Private::FPrefabInheritanceChain& Child) { return Child.Name == Candidate.Name; }))
		{
			OutRemoved.Add(MoveTemp(Candidate));
		}
	}

	// The class of each removed child: the child of its name in the nearest prefab level's template store that still has one
	for (FRemovedChild& Removed : OutRemoved)
	{
		for (const Compose::Private::FPrefabLevel& Level : PrefabLevels)
		{
			const FEntityMetaDataId TemplateChildId = HierarchyLoadingRules::FindChildByName(Level.PrefabMetaData->Templates, Level.TemplateEntityId, Removed.Name);
			if (TemplateChildId.IsSet())
			{
				Removed.ClassPath = Level.PrefabMetaData->Templates.GetClassPath(TemplateChildId);
				break;
			}
		}
	}
}

void Read::GetRemovedChildren(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<FRemovedChild>& OutRemoved)
{
	check(IsInGameThread());
	OutRemoved.Reset();
	const FMetaDataUseScope UseScope;
	Compose::Private::FPrefabInheritanceChain Chain;
	if (Private::MakeNodeChain(InTree, InNode, Chain))
	{
		GetRemovedChildEntities(Chain, InTree.GetClassMetaData(), OutRemoved);
	}
}

FString Read::MakeDisplaySegment(const FEntityMetaDataRecordPathSegment& InSegment)
{
	// The field is a property name: decoded alone, so neither an element nor a missing whole-segment name changes how it reads
	TStringBuilder<256> Text;
	Rules::GetVerseNameOfRecordKey(InSegment.Field).AppendString(Text);
	if (InSegment.IsElement())
	{
		Text << TEXT('[');
		InSegment.Element.AppendString(Text);
		Text << TEXT(']');
	}
	return FString(Text.ToView());
}

TArray<FString> Read::MakeDisplaySegments(const FEntityMetaDataRecordPath& InPath)
{
	TArray<FString> Segments;
	Segments.Reserve(InPath.Num());
	for (const FEntityMetaDataRecordPathSegment& Segment : InPath)
	{
		Segments.Add(MakeDisplaySegment(Segment));
	}
	return Segments;
}

FString Read::MakeDisplayPath(const FEntityMetaDataRecordPath& InPath)
{
	return FString::Join(MakeDisplaySegments(InPath), TEXT("."));
}

} // namespace UE::EntityMetaData
