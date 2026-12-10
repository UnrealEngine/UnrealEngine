// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/EntityMetaDataGridModel.h"

#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "Math/Color.h"
#include "MetaDataViewer/EntityMetaDataViewerDisplays.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "EntityMetaDataGridModel"

namespace UE::EntityMetaData
{

using Editor::Viewer::EGridCellBar;
using Editor::Viewer::EGridCellState;
using Editor::Viewer::EGridRowKind;
using Editor::Viewer::EGridView;
using Editor::Viewer::ExportDisplayValue;
using Editor::Viewer::FGridCell;
using Editor::Viewer::FGridOptions;
using Editor::Viewer::FGridRow;
using Editor::Viewer::LexToString;

	/**
	 * The composed value at a level: the level's own when the level has a record, else that of the next farther level that has one
	 * (a level without a record wrote nothing of its own).
	 */
	static const FEntityMetaDataComposedRecord* GetLevelValue(const Read::FEntityInheritanceLevelsReport& InReport, int32 InLevelIndex)
	{
		for (int32 Index = InLevelIndex; Index < InReport.Levels.Num(); ++Index)
		{
			if (InReport.Levels[Index].HasRecord())
			{
				return InReport.Levels[Index].Composed.GetPtrOrNull();
			}
		}
		return nullptr;
	}

	/** The value of InComponent's payload field at InPath in InRecord as text, or an empty string when InRecord has no such value. */
	static FString GetValueText(const FEntityMetaDataComposedRecord* InRecord, FName InComponent, const FEntityMetaDataRecordPath& InPath)
	{
		const FEntityMetaDataComposedComponent* Found = InRecord != nullptr ? InRecord->Components.Find(InComponent) : nullptr;
		const FProperty* Field = nullptr;
		const void* Value = Found != nullptr ? Read::FindPayloadFieldValue(*Found, InPath, Field) : nullptr;
		if (Value == nullptr)
		{
			return FString();
		}
		const FString Text = ExportDisplayValue(*Field, Value);
		return Text.IsEmpty() ? FString(TEXT("<empty>")) : Text;
	}

	/**
	 * Whether InPath is inside the value at InOwner: under it (FEntityMetaDataRecordPath::IsUnder), or, when InOwner ends with an array field
	 * itself, at or under one of that array's elements.
	 *
	 * Example: "Details[D0]" and "Details[D0].Scale" are inside "Details" (the array field Details), though not under it: an element is one
	 * segment with its field ("Details[D0]"), not a segment under the field's. "Details" is not inside "Details[D0]".
	 */
	static bool IsInsideValueAt(const FEntityMetaDataRecordPath& InPath, const FEntityMetaDataRecordPath& InOwner)
	{
		if (InPath.IsUnder(InOwner))
		{
			return true;
		}
		const int32 Last = InOwner.Num() - 1;
		if (Last < 0 || InPath.Num() <= Last || InOwner[Last].IsElement() || !InPath[Last].IsElement() || InPath[Last].Field != InOwner[Last].Field)
		{
			return false;
		}
		for (int32 Index = 0; Index < Last; ++Index)
		{
			if (!(InPath[Index] == InOwner[Index]))
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * The field InComponent wrote at InPath exactly, or null; bOutInside is true when InComponent wrote a path inside InPath (IsInsideValueAt:
	 * an element of the array at InPath counts).
	 */
	static const Compose::FPropertyPathSetAtLevel* FindWritten(const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* InComponent, const FEntityMetaDataRecordPath& InPath, bool& bOutInside)
	{
		bOutInside = false;
		if (InComponent == nullptr)
		{
			return nullptr;
		}
		const Compose::FPropertyPathSetAtLevel* Found = nullptr;
		for (const Compose::FPropertyPathSetAtLevel& Field : InComponent->SetPaths)
		{
			if (Field.Path == InPath)
			{
				Found = &Field;
			}
			else if (IsInsideValueAt(Field.Path, InPath))
			{
				bOutInside = true;
			}
		}
		return Found;
	}

	/**
	 * Whether InComponent set whole a value that InPath is inside.
	 *
	 * Results:
	 *   - true: a written path InPath is inside (IsInsideValueAt: it continues after a '.', or it is or continues one of the elements of the
	 *     array the written path names), set whole (Replace or Add);
	 *   - false for a path changed element by element (Modified): the container also keeps farther levels' elements.
	 *
	 * Example: a level that set the whole struct LocalTransform (the written path "LocalTransform", Replace) owns the value at
	 * "LocalTransform.Translation", although it wrote no path of its own there; a level that saved the whole array Details (the written path
	 * "Details", Replace) owns the value at "Details[D0].Scale".
	 */
	static bool IsInsideValueSetWhole(const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* InComponent, const FEntityMetaDataRecordPath& InPath)
	{
		if (InComponent == nullptr)
		{
			return false;
		}
		return InComponent->SetPaths.ContainsByPredicate([&InPath](const Compose::FPropertyPathSetAtLevel& Field)
		{
			return Field.Operation != EOverriddenPropertyOperation::Modified && IsInsideValueAt(InPath, Field.Path);
		});
	}

	/** Whether InPath is inside a subobject that starts from its class's defaults at the level of InComponent. */
	static bool IsUnderNewSubObject(const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* InComponent, const FEntityMetaDataRecordPath& InPath)
	{
		if (InComponent == nullptr)
		{
			return false;
		}
		return InComponent->NewSubObjects.ContainsByPredicate([&InPath](const FEntityMetaDataRecordPath& SubObject)
		{
			return InPath.IsUnder(SubObject);
		});
	}

	static bool IsStale(const FEntityMetaDataComposedRecord* InRecord, FName InComponent, const FEntityMetaDataRecordPath& InPath)
	{
		const FEntityMetaDataComposedComponent* Found = InRecord != nullptr ? InRecord->Components.Find(InComponent) : nullptr;
		return Found != nullptr && Found->StaleFields.Contains(InPath);
	}

	/** The part of InPath before its first '.', or InPath when it has none; OutRest gets the part after it (empty when none). */
	static FString SplitFirstSegment(const FString& InPath, FString* OutRest = nullptr)
	{
		FString First;
		FString Rest;
		if (!InPath.Split(TEXT("."), &First, &Rest))
		{
			First = InPath;
			Rest.Reset();
		}
		if (OutRest != nullptr)
		{
			*OutRest = Rest;
		}
		return First;
	}

	static FText DescribeWritten(const Compose::FPropertyPathSetAtLevel& InField)
	{
		switch (InField.Operation)
		{
		case EOverriddenPropertyOperation::Add:
			return LOCTEXT("WrittenAdd", "Written at this level: a subobject or element this level created");
		case EOverriddenPropertyOperation::Modified:
			return LOCTEXT("WrittenModified", "Written at this level: a container changed element by element. No value shown: the container also holds the elements of farther levels (the Result view shows the value at this level)");
		default:
			return LOCTEXT("WrittenReplace", "Written at this level");
		}
	}

	static FText DescribeSource(const Read::FEntityInheritanceLevelsReport& InReport, int32 InSourceLevel)
	{
		return InSourceLevel != INDEX_NONE ? FText::Format(LOCTEXT("FromLevel", "From {0}"), FText::FromName(InReport.Levels[InSourceLevel].DisplayName)) : LOCTEXT("ClassDefault", "Class default: no level sets it");
	}

	static FText MakeLevelTooltip(const Read::FEntityInheritanceLevelsReport::FLevel& InLevel)
	{
		FString Text = FString::Printf(TEXT("%s\n%s"), *InLevel.ObjectPath.ToString(), *InLevel.PackageName.ToString());
		Text += InLevel.Kind == Read::EInheritanceLevelKind::Instance ? TEXT("\nThe entity itself") : TEXT("\nA prefab's template entity");
		if (!InLevel.HasRecord())
		{
			Text += TEXT("\nNo record: it writes nothing for the entity");
		}
		if (InLevel.Issues != EIssue::None)
		{
			Text += FString::Printf(TEXT("\nIssues: %s"), *LexToString(InLevel.Issues));
		}
		return FText::FromString(Text);
	}

	static FString DescribeRead(const Read::FReadResult& InRead)
	{
		FString Text = UE::EntityMetaData::Read::LexToString(InRead.Status);
		if (InRead.HasStaleEntries())
		{
			Text += FString::Printf(TEXT(": %s"), *FString::Join(InRead.GetStaleEntryTexts(), TEXT(", ")));
		}
		return Text;
	}

	static FText DescribeReadTooltip(const Read::FReadResult& InRead)
	{
		return FText::FromString(FString::Printf(TEXT("Read status: %s\nIssues: %s"), *DescribeRead(InRead), *LexToString(InRead.Issues)));
	}

	/** A per-component metadata struct's values as ordered (field path, text) pairs. */
	using FFlatValues = TArray<TPair<FString, FString>>;

	static void FlattenStruct(const UScriptStruct& InStruct, const void* InMemory, const FString& InPrefix, FFlatValues& Out);

	/**
	 * Whether InStruct is listed field by field: it has fields, no text export of its own and is not serialized as a single unit (atomic or
	 * immutable). FTransform is; FVector, FRotator, FQuat and FLinearColor (immutable) are one value each.
	 */
	static bool IsListedByField(const UScriptStruct* InStruct)
	{
		return InStruct != nullptr && (InStruct->StructFlags & (STRUCT_ExportTextItemNative | STRUCT_Atomic | STRUCT_Immutable)) == 0 && TFieldIterator<FProperty>(InStruct);
	}

	/**
	 * The value InValue of InProperty as values labeled from InLabel, added to Out.
	 *
	 * Results:
	 *   - a struct listed field by field (IsListedByField): "<label>.<field>" values, at any depth;
	 *   - an array of structs listed field by field: one group per element, "<label>[<title>]". The title is the element's property that the
	 *     array names with its TitleProperty metadata (that property gets no value of its own), else the element's index;
	 *   - a map keyed by names or strings: "<label>.<key>", a struct value listed field by field under it;
	 *   - anything else: one value.
	 */
	static void FlattenValue(const FProperty& InProperty, const void* InValue, const FString& InLabel, FFlatValues& Out)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty); StructProperty != nullptr && IsListedByField(StructProperty->Struct))
		{
			FlattenStruct(*StructProperty->Struct, InValue, InLabel + TEXT("."), Out);
			return;
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(&InProperty))
		{
			if (const FStructProperty* Inner = CastField<FStructProperty>(ArrayProperty->Inner); Inner != nullptr && IsListedByField(Inner->Struct))
			{
				const FString TitleName = ArrayProperty->GetMetaData(TEXT("TitleProperty"));
				const FProperty* Title = TitleName.IsEmpty() ? nullptr : Inner->Struct->FindPropertyByName(FName(*TitleName));
				FScriptArrayHelper Helper(ArrayProperty, InValue);
				for (int32 Index = 0; Index < Helper.Num(); ++Index)
				{
					const void* Element = Helper.GetRawPtr(Index);
					const FString ElementTitle = Title != nullptr ? ExportDisplayValue(*Title, Title->ContainerPtrToValuePtr<void>(Element)) : FString::FromInt(Index);
					const FString ElementLabel = FString::Printf(TEXT("%s[%s]"), *InLabel, *ElementTitle);
					for (TFieldIterator<FProperty> It(Inner->Struct); It; ++It)
					{
						if (*It != Title)
						{
							FlattenValue(**It, It->ContainerPtrToValuePtr<void>(Element), ElementLabel + TEXT(".") + It->GetName(), Out);
						}
					}
				}
				return;
			}
		}
		if (const FMapProperty* MapProperty = CastField<FMapProperty>(&InProperty); MapProperty != nullptr && (MapProperty->KeyProp->IsA<FNameProperty>() || MapProperty->KeyProp->IsA<FStrProperty>()))
		{
			FScriptMapHelper Helper(MapProperty, InValue);
			for (FScriptMapHelper::FIterator It(Helper); It; ++It)
			{
				FlattenValue(*MapProperty->ValueProp, Helper.GetValuePtr(It), InLabel + TEXT(".") + ExportDisplayValue(*MapProperty->KeyProp, Helper.GetKeyPtr(It)), Out);
			}
			return;
		}
		Out.Emplace(InLabel, ExportDisplayValue(InProperty, InValue));
	}

	/**
	 * InStruct's fields in order, each labeled InPrefix + its name, listed by FlattenValue: "LocalTransform.Translation" for FTransform's
	 * translation, "Slots[Body].Material" and "Slots[Body].ScalarParameters.Roughness" for the material slot Body.
	 */
	static void FlattenStruct(const UScriptStruct& InStruct, const void* InMemory, const FString& InPrefix, FFlatValues& Out)
	{
		for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
		{
			FlattenValue(**It, It->ContainerPtrToValuePtr<void>(InMemory), InPrefix + It->GetName(), Out);
		}
	}

	/**
	 * InReader's struct read from InRecord's component named InComponent, as values in Out.
	 *
	 * Results:
	 *   - true: Out holds the struct's values (FlattenStruct);
	 *   - false: InRecord has no component of that name that the reader reads, or the reader cannot build its struct from it;
	 *   - OutStaleSources, when given: the sources whose values may differ from loading (FComponentReader::Read).
	 *
	 * Edge cases:
	 *   - the reader sees that component alone: a level whose component of the reader's type has another name (a component replaced by one
	 *     of another name) gives no value for the row of InComponent.
	 */
	static bool BuildFlatValues(const Read::FComponentReader& InReader, const FEntityMetaDataComposedRecord* InRecord, FName InComponent, FFlatValues& Out, TArray<FName>* OutStaleSources = nullptr)
	{
		Out.Reset();
		const FEntityMetaDataComposedComponent* Component = InRecord != nullptr ? InRecord->Components.Find(InComponent) : nullptr;
		const UScriptStruct* Struct = InReader.GetValuesStruct ? InReader.GetValuesStruct() : nullptr;
		if (Component == nullptr || Struct == nullptr || !InReader.Read)
		{
			return false;
		}
		FEntityMetaDataComposedRecord ComponentOnly;
		ComponentOnly.Components.Add(InComponent, *Component);
		FInstancedStruct Values;
		Values.InitializeAs(Struct);
		if (!InReader.Read(ComponentOnly, Values.GetMutableMemory(), OutStaleSources))
		{
			return false;
		}
		FlattenStruct(*Struct, Values.GetMemory(), FString(), Out);
		return true;
	}

	static const FString* FindFlatValue(const FFlatValues& InValues, const FString& InName)
	{
		const TPair<FString, FString>* Found = InValues.FindByPredicate([&InName](const TPair<FString, FString>& Pair) { return Pair.Key == InName; });
		return Found != nullptr ? &Found->Value : nullptr;
	}

	/**
	 * Whether a value of the metadata field InFieldName of InReader's struct may differ from loading: one of the sources the field is read from
	 * (FComponentReader::GetFieldSources) is in InStaleSources.
	 */
	static bool IsMetaDataFieldStale(const Read::FComponentReader& InReader, const FString& InFieldName, const TArray<FName>& InStaleSources)
	{
		if (InStaleSources.IsEmpty() || !InReader.GetFieldSources)
		{
			return false;
		}
		TArray<FName> Sources;
		bool bFromClass = false;
		InReader.GetFieldSources(SplitFirstSegment(InFieldName), Sources, bFromClass);
		return Sources.ContainsByPredicate([&InStaleSources](FName Source) { return InStaleSources.Contains(Source); });
	}

	static TSharedPtr<FGridRow> MakeRow(EGridRowKind InKind, FName InComponent, const FText& InLabel, int32 InNumColumns)
	{
		const TSharedPtr<FGridRow> Row = MakeShared<FGridRow>();
		Row->Kind = InKind;
		Row->Component = InComponent;
		Row->Label = InLabel;
		Row->Cells.SetNum(InNumColumns);
		return Row;
	}

	/** Greys every row under InOutRow (a removed component): the rows keep their values, without the bars of a composed value. */
	static void GreyChildren(FGridRow& InOutRow)
	{
		for (const TSharedPtr<FGridRow>& Child : InOutRow.Children)
		{
			Child->bGreyed = true;
			for (FGridCell& Cell : Child->Cells)
			{
				Cell.bGreyed = true;
				Cell.Bar = EGridCellBar::None;
			}
			GreyChildren(*Child);
		}
	}

	/** Builds the rows of one entity: see FGridModel. */
	class FGridRowsBuilder
	{
	public:
		FGridRowsBuilder(const Read::FEntityInheritanceLevelsReport& InReport, const FGridOptions& InOptions, int32 InNumColumns)
			: Records(InReport)
			, Options(InOptions)
			, NumColumns(InNumColumns)
			, NumLevels(InReport.Levels.Num())
			, ClassDefaultsCell(InReport.Levels.Num() + 1)
		{
		}

		/**
		 * Whether the level at InLevelIndex is shown: every level, except in the Saved records view with FGridOptions::bOnlyEntityLevel, where
		 * only the entity's own level (EInheritanceLevelKind::Instance) is.
		 */
		bool IsShownLevel(int32 InLevelIndex) const
		{
			return Options.View != EGridView::SavedRecords || !Options.bOnlyEntityLevel || Records.Levels[InLevelIndex].Kind == Read::EInheritanceLevelKind::Instance;
		}

		/**
		 * Whether a shown level's record saved something about the component InName (an operation on it, a removal included:
		 * FLevel::ComponentRemovals): its row in the Saved records view.
		 * Also true for a component of the composed record when a shown level has a record whose component operations could not be read: that
		 * level may have saved it, and its row says so (not read).
		 */
		bool IsSavedByShownLevel(FName InName) const
		{
			for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
			{
				if (!IsShownLevel(LevelIndex))
				{
					continue;
				}
				const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[LevelIndex];
				if (Level.Components.Contains(InName) || Level.ComponentRemovals.Contains(InName) || (Level.HasRecord() && !Level.bComponentOperationsRead && Records.GetComposedOrEmpty().Components.Contains(InName)))
				{
					return true;
				}
			}
			return false;
		}

		TSharedPtr<FGridRow> MakeEntityRow() const
		{
			const TSharedPtr<FGridRow> Row = MakeRow(EGridRowKind::Entity, NAME_None, LOCTEXT("EntityRow", "Entity"), NumColumns);
			Row->Tooltip = FText::FromString(Records.EntityPath.ToString());
			FGridCell& Status = Row->Cells[0];
			Status.Value = Records.Composed.IsSet() ? DescribeRead(Records.EntityReadResult) : FString(TEXT("not composed"));
			Status.State = Records.Composed.IsSet() && Records.EntityReadResult.Status == Read::EReadStatus::Valid ? EGridCellState::NotTouched : EGridCellState::Alert;
			Status.Tooltip = DescribeReadTooltip(Records.EntityReadResult);
			// An unknown component list names no component, so the read's stale fields do not show it
			if (Records.GetComposedOrEmpty().bComponentListUnknown)
			{
				Status.Value += TEXT(" (component list unknown)");
				Status.Tooltip = FText::FromString(Status.Tooltip.ToString() + TEXT("\nA level's component list could not be read: any component a level added may be missing"));
			}
			for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
			{
				const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[LevelIndex];
				FGridCell& Cell = Row->Cells[LevelIndex + 1];
				Cell.Value = Level.HasRecord() ? FString(TEXT("record")) : FString(TEXT("no record"));
				Cell.bGreyed = !Level.HasRecord();
				Cell.Tooltip = MakeLevelTooltip(Level);
				if (Level.Issues != EIssue::None)
				{
					Cell.State = EGridCellState::Alert;
					Cell.Value += FString::Printf(TEXT(" (%s)"), *LexToString(Level.Issues));
				}
			}
			FGridCell& Class = Row->Cells[ClassDefaultsCell];
			Class.Value = Records.ClassPath.IsNull() || !Records.bClassAvailable ? FString(TEXT("class not available")) : Records.ClassPath.GetAssetName().ToString();
			Class.bGreyed = true;
			Class.Tooltip = Records.ClassPath.IsNull() ? LOCTEXT("EntityClassUnknown", "The entity's class is not known") : FText::Format(Records.bClassAvailable ? LOCTEXT("EntityClass", "The entity's class: {0}") : LOCTEXT("EntityClassNotInMemory", "The entity's class is not in memory: {0}"), FText::FromString(Records.ClassPath.ToString()));
			if (const TSharedPtr<FGridRow> Origin = MakeOriginRow())
			{
				Row->Children.Add(Origin);
			}
			return Row;
		}

		/**
		 * The row under the entity row that says where the entity comes from: "created at <instance level>" (with the prefab it is an
		 * instance of) when the entity's own record says the entity was created at its level, "inherited from <nearest prefab level>"
		 * otherwise. Null without levels.
		 */
		TSharedPtr<FGridRow> MakeOriginRow() const
		{
			if (NumLevels == 0)
			{
				return nullptr;
			}
			const Read::FEntityInheritanceLevelsReport::FLevel* NearestPrefab = Records.Levels.FindByPredicate([](const Read::FEntityInheritanceLevelsReport::FLevel& Level) { return Level.Kind == Read::EInheritanceLevelKind::Prefab; });
			const Read::FEntityInheritanceLevelsReport::FLevel& Nearest = Records.Levels[0];
			FString Text;
			FString Tooltip;
			// The level names Text shows, in order
			TArray<FName> Names;
			if (Nearest.Kind == Read::EInheritanceLevelKind::Instance && Nearest.bCreatedAtThisLevel)
			{
				Text = FString::Printf(TEXT("created at %s"), *Nearest.DisplayName.ToString());
				Names.Add(Nearest.DisplayName);
				if (NearestPrefab != nullptr)
				{
					Text += FString::Printf(TEXT(" (instance of %s)"), *NearestPrefab->DisplayName.ToString());
					Names.Add(NearestPrefab->DisplayName);
				}
				Tooltip = TEXT("The entity's record says the entity was created at its own level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel): loading always creates it");
			}
			else if (NearestPrefab != nullptr)
			{
				Text = FString::Printf(TEXT("inherited from %s"), *NearestPrefab->DisplayName.ToString());
				Names.Add(NearestPrefab->DisplayName);
				Tooltip = TEXT("The entity comes from the template of the prefab its parent is an instance of: loading creates it while that template has a child of its name");
			}
			else
			{
				Text = TEXT("not created at its level, and no prefab level");
			}
			const TSharedPtr<FGridRow> Row = MakeRow(EGridRowKind::EntityOrigin, NAME_None, FText::FromString(Text), NumColumns);
			Row->ObjectNames = MoveTemp(Names);
			Row->Tooltip = FText::FromString(Tooltip);
			return Row;
		}

		TArray<FName> GetComponentNames() const
		{
			TArray<FName> Names;
			for (const FName Name : Records.GetComposedOrEmpty().ComponentOrder)
			{
				Names.AddUnique(Name);
			}
			TArray<FName> Others;
			Records.GetComposedOrEmpty().Components.GetKeys(Others);
			for (const FEntityMetaDataUncomposedComponent& Uncomposed : Records.GetComposedOrEmpty().UncomposedComponents)
			{
				Others.AddUnique(Uncomposed.Name);
			}
			Others.Append(Records.RemovedComponents);
			for (const Read::FEntityInheritanceLevelsReport::FLevel& Level : Records.Levels)
			{
				for (const TPair<FName, Read::FEntityInheritanceLevelsReport::FLevel::FComponent>& Pair : Level.Components)
				{
					Others.AddUnique(Pair.Key);
				}
				for (const FName Removed : Level.ComponentRemovals)
				{
					Others.AddUnique(Removed);
				}
			}
			Others.Sort(FNameLexicalLess());
			for (const FName Name : Others)
			{
				Names.AddUnique(Name);
			}
			return Names;
		}

		/** Whether InName is an inherited component loading does not create (FEntityInheritanceLevelsReport::RemovedComponents). */
		bool IsRemoved(FName InName) const
		{
			return Records.RemovedComponents.Contains(InName);
		}

		TSharedPtr<FGridRow> MakeComponentRow(FName InName) const
		{
			const FEntityMetaDataComposedComponent* ComposedComponent = Records.GetComposedOrEmpty().Components.Find(InName);
			const FEntityMetaDataUncomposedComponent* Uncomposed = Records.GetComposedOrEmpty().UncomposedComponents.FindByPredicate([InName](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == InName; });
			const FTopLevelAssetPath ClassPath = ComposedComponent != nullptr ? ComposedComponent->ClassPath : Uncomposed != nullptr ? Uncomposed->ClassPath : FindLevelClass(InName);
			const FText Label = ClassPath.IsNull() ? FText::FromName(InName) : FText::FromString(FString::Printf(TEXT("%s (%s)"), *InName.ToString(), *ClassPath.GetAssetName().ToString()));
			const TSharedPtr<FGridRow> Row = MakeRow(EGridRowKind::Component, InName, Label, NumColumns);
			// The name too: the label is cut in a narrow column
			Row->Tooltip = FText::FromString(ClassPath.IsNull() ? InName.ToString() : FString::Printf(TEXT("%s\n%s"), *InName.ToString(), *ClassPath.ToString()));

			// The nearest level whose readable operations remove the component
			int32 RemovingLevel = INDEX_NONE;
			for (int32 LevelIndex = 0; LevelIndex < NumLevels && RemovingLevel == INDEX_NONE; ++LevelIndex)
			{
				RemovingLevel = Records.Levels[LevelIndex].ComponentRemovals.Contains(InName) ? LevelIndex : INDEX_NONE;
			}

			FGridCell& ComposedCell = Row->Cells[0];
			if (const Read::FReadResult* Read = Records.ComponentReadResults.Find(InName))
			{
				ComposedCell.Value = DescribeRead(*Read);
				ComposedCell.State = Read->Status == Read::EReadStatus::Valid ? EGridCellState::NotTouched : EGridCellState::Alert;
				ComposedCell.Tooltip = DescribeReadTooltip(*Read);
			}
			else if (Uncomposed != nullptr)
			{
				ComposedCell.Value = TEXT("unresolved");
				ComposedCell.State = EGridCellState::Alert;
				ComposedCell.Tooltip = LOCTEXT("UncomposedComponent", "Compose could not resolve it (its class is not in memory, or its values are unreadable): it may differ from loading");
			}
			else if (IsRemoved(InName))
			{
				// Greyed and closed: what the levels saved for it stays listed, folded away
				Row->bGreyed = true;
				Row->bCollapsedByDefault = true;
				ComposedCell.State = EGridCellState::Removed;
				// A level whose component operations could not be read, nearer than the removing level (any level when no level read removes
				// it), may have added a component of that name again: compose leaves that level's components out, so it is not known
				bool bUnreadNearerThanRemoval = false;
				for (int32 LevelIndex = 0; LevelIndex < (RemovingLevel != INDEX_NONE ? RemovingLevel : NumLevels); ++LevelIndex)
				{
					bUnreadNearerThanRemoval |= Records.Levels[LevelIndex].HasRecord() && !Records.Levels[LevelIndex].bComponentOperationsRead;
				}
				if (RemovingLevel != INDEX_NONE)
				{
					ComposedCell.Value = FString::Printf(TEXT("removed at %s"), *Records.Levels[RemovingLevel].DisplayName.ToString());
					ComposedCell.ObjectNames.Add(Records.Levels[RemovingLevel].DisplayName);
					if (bUnreadNearerThanRemoval)
					{
						ComposedCell.State = EGridCellState::Undetermined;
						ComposedCell.Tooltip = FText::Format(LOCTEXT("RemovedComponentAtMaybeReAdded", "Removed at {0}, unless a nearer level whose component operations could not be read added it again (see the level cells)"), FText::FromName(Records.Levels[RemovingLevel].DisplayName));
					}
					else
					{
						ComposedCell.SourceLevel = RemovingLevel;
						ComposedCell.Bar = EGridCellBar::Level;
						ComposedCell.Tooltip = FText::Format(LOCTEXT("RemovedComponentAt", "Removed at {0}: loading does not create it"), FText::FromName(Records.Levels[RemovingLevel].DisplayName));
					}
				}
				else
				{
					ComposedCell.Value = TEXT("removed");
					if (bUnreadNearerThanRemoval)
					{
						ComposedCell.State = EGridCellState::Undetermined;
						ComposedCell.Tooltip = LOCTEXT("RemovedComponentUnreadMaybeReAdded", "Removed at a level whose operations could not be read, unless a level whose component operations could not be read added it again (see the level cells)");
					}
					else
					{
						ComposedCell.Tooltip = LOCTEXT("RemovedComponentUnread", "Removed at a level whose operations could not be read: loading does not create it");
					}
				}
			}
			else if (ComposedComponent == nullptr)
			{
				ComposedCell.Value = TEXT("not created");
				ComposedCell.bGreyed = true;
			}

			for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
			{
				const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[LevelIndex];
				FGridCell& Cell = Row->Cells[LevelIndex + 1];
				if (Level.HasRecord() && !Level.bComponentOperationsRead)
				{
					Cell.State = EGridCellState::Undetermined;
					Cell.Value = TEXT("not read");
					Cell.Tooltip = LOCTEXT("OperationsNotRead", "This level's component operations could not be read (its base cannot be read, or its components delta)");
					continue;
				}
				const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Level.Components.Find(InName);
				const bool bRemovedHere = Level.ComponentRemovals.Contains(InName);
				if (Touched == nullptr)
				{
					if (bRemovedHere)
					{
						Cell.State = EGridCellState::Removed;
						Cell.Value = TEXT("removed");
						Cell.Tooltip = FText::FromString(FString::Printf(TEXT("Removed at this level\nSaved as '%s'"), *InName.ToString()));
						if (LevelIndex == RemovingLevel && Row->Cells[0].Bar == EGridCellBar::Level)
						{
							Cell.SourceLevel = LevelIndex;
							Cell.Bar = EGridCellBar::Level;
						}
					}
					continue;
				}
				FString Saved = FString::Printf(TEXT("Saved as '%s'%s"), *Touched->SavedName.ToString(), Touched->ClassPath.IsNull() ? TEXT("") : *FString::Printf(TEXT(", class %s"), *Touched->ClassPath.ToString()));
				if (Touched->bUnreadable || Touched->bLeftOut)
				{
					Cell.State = EGridCellState::Alert;
					Cell.Value = Touched->bLeftOut ? TEXT("left out") : TEXT("unresolved");
					Cell.Tooltip = Touched->bLeftOut ? LOCTEXT("LeftOut", "Compose leaves it out at this level, as loading drops it (its class is removed by a redirect, or no longer exists)") : LOCTEXT("Unreadable", "Compose could not resolve it at this level: its class is not in memory, or its values are unreadable");
					continue;
				}
				if (Touched->Operation == EOverriddenPropertyOperation::Add)
				{
					Cell.State = EGridCellState::Added;
					Cell.Value = Touched->bSavedWithoutValues ? TEXT("added (without values)") : Touched->bWholeComponent ? TEXT("added, set whole") : TEXT("added");
					Saved = TEXT("Added at this level\n") + Saved;
				}
				else if (Touched->bWholeComponent)
				{
					Cell.State = EGridCellState::SetWhole;
					Cell.Value = TEXT("set whole");
					Saved = TEXT("The level set the whole component: every value of it is this level's\n") + Saved;
				}
				else
				{
					Cell.State = EGridCellState::Written;
					Cell.Value = Touched->bSavedWithoutValues ? TEXT("listed without values") : TEXT("modified");
					if (!Touched->bSavedWithoutValues)
					{
						Saved = TEXT("Modified at this level\n") + Saved;
					}
				}
				if (Touched->bClassReplaced)
				{
					const FString Replaced = FString::Printf(TEXT("%s -> %s"), *Touched->InheritedClassPath.GetAssetName().ToString(), *Touched->ClassPath.GetAssetName().ToString());
					Cell.Value = Touched->Operation == EOverriddenPropertyOperation::Add ? FString::Printf(TEXT("%s, class replaced (%s)"), *Cell.Value, *Replaced) : FString::Printf(TEXT("class replaced (%s)"), *Replaced);
					Saved = FString::Printf(TEXT("Class replaced at this level: %s -> %s\n"), *Touched->InheritedClassPath.ToString(), *Touched->ClassPath.ToString()) + Saved;
				}
				if (bRemovedHere)
				{
					// A component of the level's own under the name of an inherited one it removed (FLevel::ComponentRemovals)
					Saved = TEXT("Also removed at this level: the inherited component of this name\n") + Saved;
				}
				Cell.Tooltip = FText::FromString(Saved);
			}

			FGridCell& Class = Row->Cells[ClassDefaultsCell];
			Class.bGreyed = true;
			if (const FEntityMetaDataComposedComponent* Defaults = Records.ClassDefaults.Components.Find(InName))
			{
				Class.Value = Defaults->ClassPath.GetAssetName().ToString();
				Class.Tooltip = FText::Format(LOCTEXT("ComponentClassDefaults", "The class defaults of {0}: the values no level overrides"), FText::FromString(Defaults->ClassPath.ToString()));
			}
			else
			{
				Class.Value = TEXT("class not available");
				Class.Tooltip = LOCTEXT("ComponentClassNotAvailable", "The component's class is not in memory (or has no recorded values): its class defaults cannot be shown");
			}
			return Row;
		}

		/**
		 * The Saved records view's rows of a component row: one row per value some shown level's record saved, as a tree of its path's segments,
		 * each labelled with its segment as shown (Read::MakeDisplaySegments), the payload field names in its tooltip.
		 */
		void AddSavedProperties(FGridRow& InOutComponentRow) const
		{
			const FName Name = InOutComponentRow.Component;
			TArray<FEntityMetaDataRecordPath> Paths;
			for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
			{
				const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = IsShownLevel(LevelIndex) ? Records.Levels[LevelIndex].Components.Find(Name) : nullptr;
				if (Touched == nullptr)
				{
					continue;
				}
				for (const Compose::FPropertyPathSetAtLevel& Field : Touched->SetPaths)
				{
					Paths.AddUnique(Field.Path);
				}
			}

			// One row per path, as a tree of its segments: a subobject or a struct written inside is a row with children. Each row shows the
			// decoded segment (the Verse name) and keeps the decoded path, which the tests look it up by; the tooltip names the payload path
			TMap<FEntityMetaDataRecordPath, TSharedPtr<FGridRow>> RowsByPath;
			TSet<FEntityMetaDataRecordPath> Listed;
			for (const FEntityMetaDataRecordPath& Path : Paths)
			{
				// One shown text per segment
				const TArray<FString> DisplaySegments = Read::MakeDisplaySegments(Path);
				FGridRow* Parent = &InOutComponentRow;
				FString DisplayPrefix;
				for (int32 Index = 0; Index < Path.Num(); ++Index)
				{
					const FEntityMetaDataRecordPath Prefix = Path.Left(Index + 1);
					DisplayPrefix = Index == 0 ? DisplaySegments[Index] : DisplayPrefix + TEXT(".") + DisplaySegments[Index];
					TSharedPtr<FGridRow>& Row = RowsByPath.FindOrAdd(Prefix);
					if (!Row.IsValid())
					{
						Row = MakeRow(EGridRowKind::Property, Name, FText::FromString(DisplaySegments[Index]), NumColumns);
						Row->Path = Prefix;
						Row->DisplayPath = DisplayPrefix;
						Row->Tooltip = FText::FromString(FString::Printf(TEXT("%s\nPayload field %s"), *DisplayPrefix, *Prefix.ToString()));
						Parent->Children.Add(Row);
					}
					Parent = Row.Get();
				}
				Listed.Add(Path);
			}
			for (const TPair<FEntityMetaDataRecordPath, TSharedPtr<FGridRow>>& Pair : RowsByPath)
			{
				FillPropertyCells(Listed.Contains(Pair.Key), *Pair.Value);
			}
		}

		/**
		 * Whether what the level InLevelIndex wrote of the component InName is unknown: the level has a record whose component operations
		 * could not be read (its component entries are missing or partial), or compose could not resolve the component at that level, or
		 * left it out.
		 */
		bool IsLevelComponentUnread(int32 InLevelIndex, FName InName) const
		{
			const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[InLevelIndex];
			if (Level.HasRecord() && !Level.bComponentOperationsRead)
			{
				return true;
			}
			const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Level.Components.Find(InName);
			return Touched != nullptr && (Touched->bUnreadable || Touched->bLeftOut);
		}

		/**
		 * Whether the level InLevelIndex changed (added or modified) the component InName, which a metadata field is read from, and what it
		 * wrote of it is known (not IsLevelComponentUnread).
		 */
		bool IsMetaDataComponentWritten(int32 InLevelIndex, FName InName) const
		{
			const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[InLevelIndex];
			const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Level.Components.Find(InName);
			return Level.HasRecord() && !IsLevelComponentUnread(InLevelIndex, InName) && Touched != nullptr && Touched->Operation != EOverriddenPropertyOperation::None;
		}

		/**
		 * The level cells of a Saved records view row: what each level's record saved of the value at InOutRow's path. Only the level cells: the
		 * view shows no composed value and no class defaults (Build keeps only its level columns).
		 */
		void FillPropertyCells(bool bInHasValue, FGridRow& InOutRow) const
		{
			const FName Name = InOutRow.Component;
			int32 NearestWriter = INDEX_NONE;
			for (int32 LevelIndex = NumLevels - 1; LevelIndex >= 0; --LevelIndex)
			{
				// From the farthest level to the nearest: each column knows the nearest level at or farther than it that wrote the value
				const Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels[LevelIndex];
				const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Level.Components.Find(Name);
				bool bInside = false;
				const Compose::FPropertyPathSetAtLevel* Written = FindWritten(Touched, InOutRow.Path, bInside);
				const bool bWholeComponent = Touched != nullptr && Touched->bWholeComponent;
				const bool bNewSubObject = Touched != nullptr && IsUnderNewSubObject(Touched, InOutRow.Path);
				// A value inside a struct or container the level set whole is the level's, though no path of the level names it
				const bool bInsideSetWhole = Written == nullptr && Touched != nullptr && IsInsideValueSetWhole(Touched, InOutRow.Path);
				const bool bOperationsUnread = Level.HasRecord() && !Level.bComponentOperationsRead;
				if (!bOperationsUnread && (Written != nullptr || bWholeComponent || bNewSubObject || bInsideSetWhole))
				{
					NearestWriter = LevelIndex;
				}
				FGridCell& Cell = InOutRow.Cells[LevelIndex + 1];
				Cell.SourceLevel = NearestWriter;
				const bool bUnread = IsLevelComponentUnread(LevelIndex, Name);
				const bool bWroteValue = Written != nullptr || bNewSubObject || bInsideSetWhole || bWholeComponent;
				if (bOperationsUnread)
				{
					// Unknown whether the level wrote the value: its operations, which say what it wrote, could not be read
					Cell.State = EGridCellState::Undetermined;
					Cell.Tooltip = LOCTEXT("OperationsNotRead", "This level's component operations could not be read (its base cannot be read, or its components delta)");
				}
				else if (bUnread)
				{
					Cell.State = EGridCellState::Alert;
					Cell.Tooltip = LOCTEXT("ValuesNotRead", "This level's values of the component could not be read");
				}
				else if (bWroteValue && IsStale(Level.Composed.GetPtrOrNull(), Name, InOutRow.Path))
				{
					Cell.State = EGridCellState::Alert;
					Cell.Tooltip = LOCTEXT("StaleValue", "May differ from loading: a level saved it while the record rules did not record it");
				}
				else if (Written != nullptr)
				{
					Cell.State = bInside ? EGridCellState::WrittenHereAndInside : EGridCellState::Written;
					Cell.Tooltip = DescribeWritten(*Written);
				}
				else if (bNewSubObject)
				{
					Cell.State = EGridCellState::SetWhole;
					Cell.Tooltip = LOCTEXT("SetWholeSubObject", "Inside a subobject this level created: every value of it is this level's");
				}
				else if (bInsideSetWhole)
				{
					Cell.State = EGridCellState::SetWhole;
					Cell.Tooltip = LOCTEXT("SetWholeValue", "Inside a value this level set whole: every value of it is this level's");
				}
				else if (bWholeComponent)
				{
					Cell.State = EGridCellState::InWholeComponent;
					Cell.Tooltip = LOCTEXT("InWholeComponent", "The level set the whole component (see the component row): every value of it is this level's");
				}
				else if (bInside)
				{
					Cell.State = EGridCellState::WrittenInside;
					Cell.Tooltip = LOCTEXT("WrittenInside", "Values inside it written at this level");
				}
				if (Cell.State != EGridCellState::NotTouched)
				{
					Cell.Tooltip = FText::Format(LOCTEXT("SavedByLevel", "Saved by {0}'s record: {1}"), FText::FromName(Level.DisplayName), Cell.Tooltip);
				}
				// A level shows a value only where its own record saved the whole of it: a value it replaced or created, or a value inside a
				// subobject, a struct or a container, or a component it set whole. The level's composed value then holds nothing of a farther
				// level there. A container it changed element by element (Modified), or a value it wrote only parts of (WrittenInside), also
				// holds farther levels' values: the state is shown, not the value.
				const bool bSavedWhole = !bUnread && ((Written != nullptr && Written->Operation != EOverriddenPropertyOperation::Modified) || bNewSubObject || bInsideSetWhole || bWholeComponent);
				if (bInHasValue && bSavedWhole)
				{
					Cell.Value = GetValueText(GetLevelValue(Records, LevelIndex), Name, InOutRow.Path);
				}
			}
		}

		void AddMetaDataRows(FGridRow& InOutComponentRow) const
		{
			const FName Name = InOutComponentRow.Component;
			const FEntityMetaDataComposedComponent* ComposedComponent = Records.GetComposedOrEmpty().Components.Find(Name);
			if (ComposedComponent == nullptr)
			{
				return;
			}
			// Every registered component reader that reads this component of the composed record
			Read::ForEachComponentReader([this, ComposedComponent, &InOutComponentRow](const Read::FComponentReader& Reader)
			{
				const UScriptStruct* Struct = Reader.GetValuesStruct ? Reader.GetValuesStruct() : nullptr;
				if (Struct != nullptr && Reader.FindComponent && Reader.FindComponent(Records.GetComposedOrEmpty()) == ComposedComponent)
				{
					AddMetaDataStruct(Reader, *Struct, InOutComponentRow);
				}
			});
		}

		void AddMetaDataStruct(const Read::FComponentReader& InReader, const UScriptStruct& InStruct, FGridRow& InOutComponentRow) const
		{
			const FString StructName = InStruct.GetStructCPPName();
			const FName Name = InOutComponentRow.Component;
			FFlatValues ComposedValues;
			TArray<FName> StaleSources;
			if (!BuildFlatValues(InReader, &Records.GetComposedOrEmpty(), Name, ComposedValues, &StaleSources))
			{
				return;
			}
			TArray<FFlatValues> LevelValues;
			TArray<bool> bLevelHasValues;
			// Each level's own stale sources: a field stale at a level that a nearer level overwrites is stale nowhere else
			TArray<TArray<FName>> LevelStaleSources;
			LevelValues.SetNum(NumLevels);
			bLevelHasValues.SetNum(NumLevels);
			LevelStaleSources.SetNum(NumLevels);
			TArray<FString> Names;
			for (const TPair<FString, FString>& Pair : ComposedValues)
			{
				Names.AddUnique(Pair.Key);
			}
			for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
			{
				bLevelHasValues[LevelIndex] = BuildFlatValues(InReader, GetLevelValue(Records, LevelIndex), Name, LevelValues[LevelIndex], &LevelStaleSources[LevelIndex]);
				for (const TPair<FString, FString>& Pair : LevelValues[LevelIndex])
				{
					Names.AddUnique(Pair.Key);
				}
			}
			// The class defaults: the struct built from the component's class defaults alone
			FFlatValues DefaultValues;
			bool bHasDefaults = false;
			if (const FEntityMetaDataComposedComponent* Defaults = Records.ClassDefaults.Components.Find(Name))
			{
				FEntityMetaDataComposedRecord DefaultsRecord;
				DefaultsRecord.Components.Add(Name, *Defaults);
				bHasDefaults = BuildFlatValues(InReader, &DefaultsRecord, Name, DefaultValues);
			}
			// A field only the class defaults hold gets a row too: a level that changed the component and no longer has it dropped it. Example: the
			// class's default material in slot Tan has the scalar parameter Roughness, and prefab P puts another material without it in Tan
			for (const TPair<FString, FString>& Pair : DefaultValues)
			{
				Names.AddUnique(Pair.Key);
			}

			const TSharedPtr<FGridRow> Group = MakeRow(EGridRowKind::MetaDataStruct, Name, FText::FromString(StructName), NumColumns);
			Group->StructName = StructName;
			Group->Tooltip = LOCTEXT("MetaDataStructTooltip", "The component's metadata struct, as the readers build it from each level's composed record. An icon marks a value a level sets.");
			TMap<FString, TSharedPtr<FGridRow>> Parents;
			for (const FString& FieldName : Names)
			{
				const TSharedPtr<FGridRow> Row = MakeMetaDataFieldRow(Name, InReader, *StructName, FieldName, ComposedValues, StaleSources, LevelValues, bLevelHasValues, LevelStaleSources, bHasDefaults ? &DefaultValues : nullptr);
				if (!Row.IsValid())
				{
					continue;
				}
				// A value of a struct field ("LocalTransform.Translation") or of a material slot ("Slots[Tan].Material") goes under a row for its
				// first segment
				FString ParentName;
				FString Leaf;
				if (!FieldName.Split(TEXT("."), &ParentName, &Leaf))
				{
					Group->Children.Add(Row);
					continue;
				}
				TSharedPtr<FGridRow>& Parent = Parents.FindOrAdd(ParentName);
				if (!Parent.IsValid())
				{
					Parent = MakeRow(EGridRowKind::MetaDataField, Name, FText::FromString(ParentName), NumColumns);
					Parent->FieldPath = ParentName;
					Parent->Tooltip = FText::FromString(FString::Printf(TEXT("%s.%s"), *StructName, *ParentName));
					Parent->bInheritedOnly = true;
					Group->Children.Add(Parent);
				}
				Parent->bInheritedOnly &= Row->bInheritedOnly;
				for (int32 LevelIndex = 0; LevelIndex < NumLevels; ++LevelIndex)
				{
					const EGridCellState ChildState = Row->Cells[LevelIndex + 1].State;
					FGridCell& Cell = Parent->Cells[LevelIndex + 1];
					if (Cell.State == EGridCellState::NotTouched && (ChildState == EGridCellState::Written || ChildState == EGridCellState::InWholeComponent))
					{
						Cell.State = ChildState == EGridCellState::Written ? EGridCellState::WrittenInside : EGridCellState::InWholeComponent;
						Cell.Tooltip = LOCTEXT("MetaDataWrittenInside", "Values inside it set at this level");
					}
				}
				Parent->Children.Add(Row);
			}
			if (Group->Children.IsEmpty())
			{
				Group->Cells[0].Value = TEXT("every field at its class default");
				Group->Cells[0].bGreyed = true;
				Group->Cells[0].Tooltip = LOCTEXT("MetaDataAllDefaults", "No level sets a field of this struct; Show inherited fields lists them");
			}
			InOutComponentRow.Children.Add(Group);
		}

		/**
		 * The row of one field of a metadata struct.
		 *
		 * Results:
		 *   - null when all of these hold: no level sets the field; no level's values of the component are unknown (Undetermined: such a level
		 *     may set it); no level that changed the component holds the field stale; "Show inherited fields" is off.
		 *   - otherwise the row. Each level cell shows the value at that level, every farther level applied.
		 *
		 * The state of a level cell:
		 *   - override icon: the level's own record changed the component the field is read from (added or modified it), and the field's
		 *     value there differs from the next farther level's (the class default for the farthest level);
		 *   - override icon too: the level changed the component and the field a farther level gives is gone there. The level dropped it, and
		 *     is the source of the composed value;
		 *   - greyed otherwise;
		 *   - Undetermined: what the level wrote of the component is unknown (IsLevelComponentUnread);
		 *   - Alert: the level changed the component and the field is stale at that level (InLevelStaleSources, each level's own).
		 *
		 * Edge cases:
		 *   - a level that sets a field to the value a farther level already gives it is not marked; the Saved records view shows what each
		 *     record saved.
		 */
		TSharedPtr<FGridRow> MakeMetaDataFieldRow(FName InName, const Read::FComponentReader& InReader, const TCHAR* InStructName, const FString& InFieldName, const FFlatValues& InComposedValues, const TArray<FName>& InStaleSources, const TArray<FFlatValues>& InLevelValues, const TArray<bool>& bInLevelHasValues, const TArray<TArray<FName>>& InLevelStaleSources, const FFlatValues* InDefaultValues) const
		{
			// The label under the row of the first segment: the rest ("Translation", "ScalarParameters.Roughness")
			FString Leaf = InFieldName;
			int32 Dot = INDEX_NONE;
			if (InFieldName.FindChar(TEXT('.'), Dot))
			{
				Leaf = InFieldName.RightChop(Dot + 1);
			}
			const TSharedPtr<FGridRow> Row = MakeRow(EGridRowKind::MetaDataField, InName, FText::FromString(Leaf), NumColumns);
			Row->FieldPath = InFieldName;
			Row->Tooltip = FText::FromString(FString::Printf(TEXT("%s.%s"), InStructName, *InFieldName));
			int32 NearestWriter = INDEX_NONE;
			bool bAnyUndetermined = false;
			// A level nearer than the nearest known writer could not be read: it may write the field too, so the source is unknown. Example: prefab
			// P_Truck sets the field, and the operations of its instance Truck_1 could not be read
			bool bUnreadNearerThanWriter = false;
			// A level changed the component and the field is stale there: the row stays, so that the alert shows
			bool bAnyAlert = false;
			// The value each level's own is compared with: the class default, then each farther level's value
			const FString* FartherValue = InDefaultValues != nullptr ? FindFlatValue(*InDefaultValues, InFieldName) : nullptr;
			for (int32 LevelIndex = NumLevels - 1; LevelIndex >= 0; --LevelIndex)
			{
				FGridCell& Cell = Row->Cells[LevelIndex + 1];
				if (Records.Levels[LevelIndex].ComponentRemovals.Contains(InName))
				{
					// The level removed the inherited component: a component a nearer level adds under that name, or one of the level's own that
					// compose renamed into it (FLevel::ComponentRemovals), starts from the class defaults again, and no farther level is the
					// source of its values. Example: prefab P_Truck sets Headlight's priority to 13, prefab P_TruckLite removes Headlight, and
					// Truck_1 adds a new Headlight with the priority 13: Truck_1 wrote 13, P_Truck did not. A farther level that could not be
					// read went with the removed component too, so it leaves the source known
					FartherValue = InDefaultValues != nullptr ? FindFlatValue(*InDefaultValues, InFieldName) : nullptr;
					NearestWriter = INDEX_NONE;
					bUnreadNearerThanWriter = false;
					bAnyUndetermined = false;
				}
				const FString* Value = bInLevelHasValues[LevelIndex] ? FindFlatValue(InLevelValues[LevelIndex], InFieldName) : nullptr;
				if (Value == nullptr)
				{
					// The level's values of the component could not be read (compose could not resolve the component there, or the level's
					// component operations could not be read): what the level holds is unknown, as its component row says
					if (!bInLevelHasValues[LevelIndex] && Records.Levels[LevelIndex].HasRecord() && IsLevelComponentUnread(LevelIndex, InName))
					{
						Cell.State = EGridCellState::Undetermined;
						Cell.Tooltip = LOCTEXT("MetaDataValuesNotRead", "Not read: this level's values of the component could not be read (see the component row)");
						bAnyUndetermined = true;
						bUnreadNearerThanWriter = NearestWriter != INDEX_NONE;
					}
					else if (bInLevelHasValues[LevelIndex] && FartherValue != nullptr && IsMetaDataComponentWritten(LevelIndex, InName))
					{
						// The level's values were read and no longer hold a field a farther level gives, and the level changed the component: the
						// level dropped the value, and is the source of the composed result's. Example: prefab P's slot Tan holds a material with
						// the scalar parameter Roughness, and instance I puts another material without it in Tan: I drops Roughness
						FartherValue = nullptr;
						NearestWriter = LevelIndex;
						bUnreadNearerThanWriter = false;
						Cell.SourceLevel = NearestWriter;
						Cell.State = EGridCellState::Written;
						Cell.Tooltip = FText::Format(LOCTEXT("MetaDataDroppedAtLevel", "Value at {0}'s level, every farther level applied: none\nThis level changed the component, and no longer has this value"), FText::FromName(Records.Levels[LevelIndex].DisplayName));
					}
					continue;
				}
				const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Records.Levels[LevelIndex].Components.Find(InName);
				const bool bUnread = Records.Levels[LevelIndex].HasRecord() && IsLevelComponentUnread(LevelIndex, InName);
				// The level changed the component the field is read from (its property rows show which values)
				const bool bComponentWritten = IsMetaDataComponentWritten(LevelIndex, InName);
				// and changed this field's value: an added component also holds every value it leaves at the class default
				const bool bWritten = bComponentWritten && (FartherValue == nullptr || *Value != *FartherValue);
				FartherValue = Value;
				NearestWriter = bWritten ? LevelIndex : NearestWriter;
				bUnreadNearerThanWriter = bWritten ? false : bUnreadNearerThanWriter;
				Cell.Value = *Value;
				Cell.SourceLevel = NearestWriter;
				const FText ValueAtLevel = FText::Format(LOCTEXT("MetaDataValueAtLevel", "Value at {0}'s level, every farther level applied"), FText::FromName(Records.Levels[LevelIndex].DisplayName));
				if (bUnread)
				{
					bAnyUndetermined = true;
					bUnreadNearerThanWriter = NearestWriter != INDEX_NONE && NearestWriter != LevelIndex;
					Cell.State = EGridCellState::Undetermined;
					Cell.Tooltip = FText::Format(LOCTEXT("MetaDataNotRead", "{0}\nNot read: whether this level wrote it is unknown (its component operations could not be read, or compose could not resolve the component here)"), ValueAtLevel);
				}
				else if (!bWritten)
				{
					Cell.bGreyed = true;
					Cell.Tooltip = FText::Format(LOCTEXT("MetaDataNotSetAtLevel", "{0}: not set at this level"), ValueAtLevel);
				}
				else if (Touched != nullptr && Touched->bWholeComponent)
				{
					Cell.State = EGridCellState::InWholeComponent;
					Cell.Tooltip = FText::Format(LOCTEXT("MetaDataInWholeComponent", "{0}\nThe level set the whole component (see the component row), with this value"), ValueAtLevel);
				}
				else
				{
					Cell.State = EGridCellState::Written;
					Cell.Tooltip = FText::Format(LOCTEXT("MetaDataWritten", "{0}\nThis level changed the component, and this value (its property rows show which values)"), ValueAtLevel);
				}
				if (bComponentWritten && IsMetaDataFieldStale(InReader, InFieldName, InLevelStaleSources[LevelIndex]))
				{
					bAnyAlert = true;
					Cell.State = EGridCellState::Alert;
					Cell.Tooltip = FText::Format(LOCTEXT("MetaDataStaleAtLevel", "{0}\nMay differ from loading at this level: the payload lacks a value the field is read from, or holds one that cannot be converted"), ValueAtLevel);
				}
			}
			// A level whose values are unknown may set the field: the row stays, so that the struct does not read as at its class defaults
			if (NearestWriter == INDEX_NONE && !bAnyUndetermined && !bAnyAlert && !Options.bShowInheritedFields)
			{
				return nullptr;
			}
			Row->bInheritedOnly = NearestWriter == INDEX_NONE && !bAnyUndetermined && !bAnyAlert;

			FGridCell& ComposedCell = Row->Cells[0];
			const FString* ComposedValue = FindFlatValue(InComposedValues, InFieldName);
			ComposedCell.Value = ComposedValue != nullptr ? *ComposedValue : FString();
			ComposedCell.SourceLevel = NearestWriter;
			FGridCell& Class = Row->Cells[ClassDefaultsCell];
			const FString* DefaultValue = InDefaultValues != nullptr ? FindFlatValue(*InDefaultValues, InFieldName) : nullptr;
			Class.Value = DefaultValue != nullptr ? *DefaultValue : FString();
			Class.bGreyed = true;
			Class.bFromClassDefaults = true;
			Class.Tooltip = LOCTEXT("MetaDataClassDefault", "The field built from the component's class defaults alone");
			if (NearestWriter != INDEX_NONE && bUnreadNearerThanWriter)
			{
				// A farther level writes the field, but a nearer level whose values of the component are unknown may write it too: the source is
				// unknown, not that farther level
				ComposedCell.SourceLevel = INDEX_NONE;
				ComposedCell.State = EGridCellState::Undetermined;
				ComposedCell.Tooltip = FText::Format(LOCTEXT("MetaDataSourceMaybeNearer", "Source unknown: {0} writes it, but a nearer level whose values of the component could not be read may write it too (see the level cells)"), FText::FromName(Records.Levels[NearestWriter].DisplayName));
			}
			else if (NearestWriter != INDEX_NONE)
			{
				ComposedCell.Bar = EGridCellBar::Level;
				ComposedCell.Tooltip = DescribeSource(Records, NearestWriter);
				Row->Cells[NearestWriter + 1].Bar = EGridCellBar::Level;
			}
			else if (bAnyUndetermined)
			{
				// No level read writes the field, but a level whose values of the component are unknown may: the source is unknown, not the
				// class default
				ComposedCell.State = EGridCellState::Undetermined;
				ComposedCell.Tooltip = LOCTEXT("MetaDataSourceNotRead", "Source unknown: no level read writes a value it is read from, but a level whose values of the component could not be read may (see the level cells)");
			}
			else
			{
				ComposedCell.bFromClassDefaults = true;
				ComposedCell.bGreyed = true;
				ComposedCell.Bar = EGridCellBar::ClassDefaults;
				ComposedCell.Tooltip = LOCTEXT("MetaDataUnchanged", "No level writes a value it is read from: the class default");
				Class.Bar = Class.Value.IsEmpty() ? EGridCellBar::None : EGridCellBar::ClassDefaults;
			}
			if (IsMetaDataFieldStale(InReader, InFieldName, InStaleSources))
			{
				ComposedCell.State = EGridCellState::Alert;
				ComposedCell.Tooltip = LOCTEXT("MetaDataStale", "May differ from loading: the payload lacks a value the field is read from, or holds one that cannot be converted");
			}
			return Row;
		}

	private:
		/** The class some level gives the component (for a component only levels name, e.g. removed ones), or an empty path. */
		FTopLevelAssetPath FindLevelClass(FName InName) const
		{
			for (const Read::FEntityInheritanceLevelsReport::FLevel& Level : Records.Levels)
			{
				if (const Read::FEntityInheritanceLevelsReport::FLevel::FComponent* Touched = Level.Components.Find(InName); Touched != nullptr && !Touched->ClassPath.IsNull())
				{
					return Touched->ClassPath;
				}
				if (const FEntityMetaDataComposedComponent* Composed = Level.HasRecord() ? Level.Composed->Components.Find(InName) : nullptr)
				{
					return Composed->ClassPath;
				}
			}
			return FTopLevelAssetPath();
		}

		const Read::FEntityInheritanceLevelsReport& Records;
		const FGridOptions& Options;
		int32 NumColumns = 0;
		int32 NumLevels = 0;
		/** The index of the Class defaults cell in each row while the rows are built: after Composed and the levels. */
		int32 ClassDefaultsCell = 0;
	};

	static void VisitRows(const TArray<TSharedPtr<FGridRow>>& InRows, int32 InDepth, TFunctionRef<void(const FGridRow& Row, int32 Depth)> InVisitor)
	{
		for (const TSharedPtr<FGridRow>& Row : InRows)
		{
			InVisitor(*Row, InDepth);
			VisitRows(Row->Children, InDepth + 1, InVisitor);
		}
	}

	/** Keeps, in every row of InRows and their children, only the cells at the indexes InKept (in that order), without their bars. */
	static void KeepCells(const TArray<TSharedPtr<FGridRow>>& InRows, const TArray<int32>& InKept)
	{
		for (const TSharedPtr<FGridRow>& Row : InRows)
		{
			TArray<FGridCell> Cells;
			Cells.Reserve(InKept.Num());
			for (const int32 Index : InKept)
			{
				FGridCell& Cell = Cells.Add_GetRef(Row->Cells[Index]);
				Cell.Bar = EGridCellBar::None;
			}
			Row->Cells = MoveTemp(Cells);
			KeepCells(Row->Children, InKept);
		}
	}

	FLinearColor Editor::Viewer::GetLevelColor(int32 InLevelIndex)
	{
		static const FColor Palette[] = { FColor(0x5B, 0x9B, 0xD5), FColor(0xD9, 0xA6, 0x5A), FColor(0x6F, 0xBF, 0x8E), FColor(0xB4, 0x8E, 0xDB), FColor(0x5C, 0xC0, 0xC0), FColor(0xD9, 0x78, 0x7A) };
		return FLinearColor(Palette[FMath::Max(InLevelIndex, 0) % UE_ARRAY_COUNT(Palette)]);
	}

	FLinearColor Editor::Viewer::GetClassDefaultsColor()
	{
		return FLinearColor(FColor(0x80, 0x80, 0x80));
	}

	void Editor::Viewer::FGridModel::Reset()
	{
		Columns.Reset();
		RootRows.Reset();
	}

	void Editor::Viewer::FGridModel::Build(const Read::FEntityInheritanceLevelsReport& InReport, const FGridOptions& InOptions)
	{
		Reset();
		const bool bSavedRecords = InOptions.View == EGridView::SavedRecords;

		FGridColumn& ComposedColumn = Columns.AddDefaulted_GetRef();
		ComposedColumn.Id = TEXT("Composed");
		ComposedColumn.Label = LOCTEXT("Composed", "Composed");
		ComposedColumn.Tooltip = LOCTEXT("ComposedTooltip", "What loading builds: every level folded. The bar at a value's left is the color of the level it comes from.");
		ComposedColumn.Kind = EGridColumnKind::Composed;
		for (int32 LevelIndex = 0; LevelIndex < InReport.Levels.Num(); ++LevelIndex)
		{
			const Read::FEntityInheritanceLevelsReport::FLevel& Level = InReport.Levels[LevelIndex];
			const FText ViewLine = bSavedRecords ? FText::Format(LOCTEXT("LevelColumnSaved", "Saved by {0}'s record: nothing inherited, nothing composed"), FText::FromName(Level.DisplayName)) : FText::Format(LOCTEXT("LevelColumnResult", "Value at {0}'s level, every farther level applied"), FText::FromName(Level.DisplayName));
			FGridColumn& Column = Columns.AddDefaulted_GetRef();
			Column.Id = FName(*FString::Printf(TEXT("Level%d"), LevelIndex));
			Column.Label = FText::FromName(Level.DisplayName);
			Column.ObjectName = Level.DisplayName;
			Column.Tooltip = FText::Format(LOCTEXT("LevelColumnTooltip", "{0}\n{1}"), MakeLevelTooltip(Level), ViewLine);
			Column.Kind = EGridColumnKind::Level;
			Column.LevelIndex = LevelIndex;
		}
		FGridColumn& ClassColumn = Columns.AddDefaulted_GetRef();
		ClassColumn.Id = TEXT("ClassDefaults");
		ClassColumn.Label = LOCTEXT("ClassDefaults", "Class defaults");
		ClassColumn.Tooltip = LOCTEXT("ClassDefaultsTooltip", "Each component's class defaults: the values no level overrides. The entity row names the entity's class.");
		ClassColumn.Kind = EGridColumnKind::ClassDefaults;

		const FGridRowsBuilder Builder(InReport, InOptions, Columns.Num());
		RootRows.Add(Builder.MakeEntityRow());
		for (const FName Name : Builder.GetComponentNames())
		{
			const bool bRemoved = Builder.IsRemoved(Name);
			if ((bRemoved && !InOptions.bShowRemoved) || (bSavedRecords && !Builder.IsSavedByShownLevel(Name)))
			{
				continue;
			}
			const TSharedPtr<FGridRow> ComponentRow = Builder.MakeComponentRow(Name);
			if (bSavedRecords)
			{
				Builder.AddSavedProperties(*ComponentRow);
			}
			else
			{
				Builder.AddMetaDataRows(*ComponentRow);
			}
			if (bRemoved)
			{
				GreyChildren(*ComponentRow);
			}
			RootRows.Add(ComponentRow);
		}

		if (bSavedRecords)
		{
			// The shown level columns only: no composed value and no class defaults, so no bar either
			TArray<int32> Kept;
			TArray<FGridColumn> KeptColumns;
			for (int32 Index = 0; Index < Columns.Num(); ++Index)
			{
				if (Columns[Index].Kind == EGridColumnKind::Level && Builder.IsShownLevel(Columns[Index].LevelIndex))
				{
					Kept.Add(Index);
					KeptColumns.Add(Columns[Index]);
				}
			}
			Columns = MoveTemp(KeptColumns);
			KeepCells(RootRows, Kept);
		}
	}

	int32 Editor::Viewer::FGridModel::FindColumn(FName InColumnId) const
	{
		return Columns.IndexOfByPredicate([InColumnId](const FGridColumn& Column) { return Column.Id == InColumnId; });
	}

	void Editor::Viewer::FGridModel::ForEachRow(TFunctionRef<void(const FGridRow& Row, int32 Depth)> InVisitor) const
	{
		VisitRows(RootRows, 0, InVisitor);
	}

	const TCHAR* Editor::Viewer::LexToString(EGridCellState InState)
	{
		switch (InState)
		{
		case EGridCellState::NotTouched:
			return TEXT("NotTouched");
		case EGridCellState::Written:
			return TEXT("Written");
		case EGridCellState::WrittenInside:
			return TEXT("WrittenInside");
		case EGridCellState::WrittenHereAndInside:
			return TEXT("WrittenHereAndInside");
		case EGridCellState::SetWhole:
			return TEXT("SetWhole");
		case EGridCellState::InWholeComponent:
			return TEXT("InWholeComponent");
		case EGridCellState::Added:
			return TEXT("Added");
		case EGridCellState::Removed:
			return TEXT("Removed");
		case EGridCellState::Alert:
			return TEXT("Alert");
		case EGridCellState::Undetermined:
			return TEXT("Undetermined");
		}
		return TEXT("Unknown");
	}
}

#undef LOCTEXT_NAMESPACE
