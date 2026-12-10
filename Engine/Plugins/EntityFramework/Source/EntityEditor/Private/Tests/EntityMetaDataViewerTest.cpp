// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaDataViewer/EntityMetaDataGridModel.h"
#include "EntityMetaDataViewerTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrProperty.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "EntityMetaDataPackageScan.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "EntityMetaDataStore.h"
#include "EntityMetaDataViewerTestTypes.h"
#include "EntityWorldMetaData.h"
#include "EntityWorldMetaDataResolvedTree.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "MetaDataViewer/EntityMetaDataEventLog.h"
#include "MetaDataViewer/EntityMetaDataTreeModel.h"
#include "MetaDataViewer/EntityMetaDataViewerDisplays.h"
#include "MetaDataViewer/SEntityMetaDataGrid.h"
#include "MetaDataViewer/SEntityMetaDataViewer.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/SubsystemCollection.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::EntityMetaData::Tests::Viewer
{
	static const TCHAR* WorldPackage = TEXT("/Temp/EntityMetaDataViewerTest");
	static const TCHAR* ExternalPackage = TEXT("/Temp/EntityMetaDataViewerTest/X");
	static const TCHAR* LevelPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity");
	static const TCHAR* APath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A");
	static const TCHAR* BPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A.B");
	static const TCHAR* XPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A.X");
	static const TCHAR* PrefabClass = TEXT("/Temp/Prefab.Prefab_C");

	static FPackageEntity& AddEntity(FPackageContents& Contents, const TCHAR* Path)
	{
		FPackageEntity& Entity = Contents.Entities.AddDefaulted_GetRef();
		Entity.Path = FSoftObjectPath(Path);
		return Entity;
	}

	/** The world package: the level entity, A (a prefab instance with a transform) owning externally saved children, and B under A. */
	static FPackageContents MakeWorld()
	{
		FPackageContents World;
		World.PackageName = FName(WorldPackage);
		AddEntity(World, LevelPath);
		FPackageEntity& A = AddEntity(World, APath);
		A.ClassPath = FTopLevelAssetPath(PrefabClass);
		A.bHasExternalChildren = true;
		FEntityMetaDataViewerTestValue Transform;
		Transform.LocalTransform = FTransform(FVector(1.0, 2.0, 3.0));
		A.Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Transform);
		AddEntity(World, BPath);
		return World;
	}

	/** X, saved in its own package under A. */
	static FPackageContents MakeExternal()
	{
		FPackageContents External;
		External.PackageName = FName(ExternalPackage);
		AddEntity(External, XPath).bExternalPackage = true;
		return External;
	}

	/** The model of InStore's resolved tree without class metadata (every entity a record): as the viewer builds it, from a resolved entity tree. */
	static void BuildModel(const FEntityMetaDataStore& InStore, Editor::Viewer::FEntityMetaDataTreeModel& OutModel)
	{
		Read::FResolvedEntityTree Tree(InStore, nullptr);
		Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
		OutModel.Build(Tree);
	}

	/** Hands InTree every announcement of InStore, as the world's tree gets the world store's; the tests hand it the change sets themselves. */
	static void FollowAnnouncements(FEntityMetaDataStore& InStore, Read::FResolvedEntityTree& InTree)
	{
		InStore.OnChanging().AddLambda([&InTree](const FEntityMetaDataStore& InChangingStore, const FEntityMetaDataPendingChanges& InPending)
		{
			Read::FResolvedEntityTreeOwnerAccess::OnStoreChanging(InTree, InChangingStore, InPending);
		});
	}

	/** Hands InTree the change set and flushes it: the tree's OnChanged then reaches its listeners. */
	static void ApplyToTree(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges, Read::FResolvedEntityTree& InTree)
	{
		Read::FResolvedEntityTreeOwnerAccess::OnStoreChanged(InTree, InStore, InChanges);
		InTree.FlushPendingChanges();
	}

	/** The names of InItem's children, in their order. */
	static FString JoinChildNames(const Editor::Viewer::FEntityMetaDataTreeItem& InItem)
	{
		TArray<FString> Names;
		for (const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem>& Child : InItem.Children)
		{
			Names.Add(Child->Name.ToString());
		}
		return FString::Join(Names, TEXT(", "));
	}

	static bool HasChild(const Editor::Viewer::FEntityMetaDataTreeItem& InItem, const TCHAR* InPath)
	{
		return InItem.FilteredChildren.ContainsByPredicate([InPath](const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem>& Child)
		{
			return Child->Path == FSoftObjectPath(InPath);
		});
	}

	/** Whether the event has a line about the entity containing the text. */
	static bool HasLine(const Editor::Viewer::FEntityMetaDataEvent& InEvent, const TCHAR* InEntityPath, const FString& InText)
	{
		return InEvent.Lines.ContainsByPredicate([InEntityPath, &InText](const Editor::Viewer::FEntityMetaDataEventLine& Line)
		{
			return Line.EntityPath == FSoftObjectPath(InEntityPath) && Line.Text.Contains(InText);
		});
	}

	/** The first line with the label, or null. */
	static const Editor::Viewer::FDisplayLine* FindDisplayLine(const TArray<Editor::Viewer::FDisplayLine>& InLines, const TCHAR* InLabel)
	{
		return InLines.FindByPredicate([InLabel](const Editor::Viewer::FDisplayLine& Line)
		{
			return Line.Label == InLabel;
		});
	}

	/**
	 * A component of the hand-made records: a mesh-like payload (FEntityMetaDataMeshComponentValues's fields) with its sort priority and cast shadow.
	 */
	static FEntityMetaDataComposedComponent MakeBody(int64 InSortPriority, bool bInCastShadow, const TCHAR* InClassPath = TEXT("/Temp/Shapes.Cube_mesh"))
	{
		FEntityMetaDataComposedComponent Component;
		Component.ClassPath = FTopLevelAssetPath(InClassPath);
		FEntityMetaDataMeshComponentValues Values;
		Values.TranslucencySortPriority = InSortPriority;
		Values.CastShadow = bInCastShadow;
		Component.Payload = FInstancedStruct::Make(Values);
		return Component;
	}

	static Compose::FPropertyPathSetAtLevel MakeWritten(const TCHAR* InPath)
	{
		return
		{
			.Path = FEntityMetaDataRecordPath::Parse(InPath),
		};
	}

	/**
	 * Hand-made level records for one entity, built without any asset.
	 *
	 * The names: a prefab P_Truck with the components Body, Headlight and Horn (class HornA); a prefab P_TruckLite derived from P_Truck;
	 * and Truck_1, an instance of P_TruckLite placed in a map M.
	 *
	 * What each level does:
	 * - Truck_1 (created at its level: its record's bCreatedAtThisLevel) sets Body's sort priority to 17, removes Headlight and replaces Horn's
	 *   class (HornA -> HornB).
	 * - P_TruckLite sets Body's sort priority to 13 and its cast shadow (marked stale at the P_TruckLite level), and adds Siren.
	 * - P_Truck's component operations cannot be read (bComponentOperationsRead is false on the P_Truck level).
	 *
	 * The entity's class is P_TruckLite_C (in memory). Class defaults: Body, Headlight and Horn with sort priority 0 and cast shadow on;
	 * Siren's class has none (its class defaults are "not available").
	 */
	static Read::FEntityInheritanceLevelsReport MakeTruckRecords()
	{
		Read::FEntityInheritanceLevelsReport Records;
		Records.EntityPath = FSoftObjectPath(TEXT("/Temp/M.M:PersistentLevel.Truck_1"));
		Records.Composed.Emplace();
		Records.EntityReadResult.Status = Read::EReadStatus::Valid;
		Records.Composed->Components.Add(TEXT("Body"), MakeBody(17, false));
		Records.Composed->Components.Add(TEXT("Siren"), MakeBody(0, true, TEXT("/Temp/Shapes.Siren")));
		Records.Composed->Components.Add(TEXT("Horn"), MakeBody(0, true, TEXT("/Temp/Shapes.HornB")));
		Records.ComponentReadResults.Add(TEXT("Body")).Status = Read::EReadStatus::Valid;
		Records.RemovedComponents.Add(TEXT("Headlight"));
		Records.ClassPath = FTopLevelAssetPath(TEXT("/Temp/P_TruckLite.P_TruckLite_C"));
		Records.bClassAvailable = true;
		Records.ClassDefaults.Components.Add(TEXT("Body"), MakeBody(0, true));
		Records.ClassDefaults.Components.Add(TEXT("Headlight"), MakeBody(0, true));
		Records.ClassDefaults.Components.Add(TEXT("Horn"), MakeBody(0, true, TEXT("/Temp/Shapes.HornB")));

		Read::FEntityInheritanceLevelsReport::FLevel& Instance = Records.Levels.AddDefaulted_GetRef();
		Instance.Kind = Read::EInheritanceLevelKind::Instance;
		Instance.DisplayName = TEXT("Truck_1");
		Instance.ObjectPath = Records.EntityPath;
		Instance.PackageName = TEXT("/Temp/M");
		Instance.bCreatedAtThisLevel = true;
		Instance.bComponentOperationsRead = true;
		Instance.Composed = *Records.Composed;
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& InstanceBody = Instance.Components.Add(TEXT("Body"));
		InstanceBody.Operation = EOverriddenPropertyOperation::Modified;
		InstanceBody.SetPaths.Add(MakeWritten(TEXT("TranslucencySortPriority")));
		Instance.ComponentRemovals.Add(TEXT("Headlight"));
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Horn = Instance.Components.Add(TEXT("Horn"));
		Horn.Operation = EOverriddenPropertyOperation::Modified;
		Horn.bClassReplaced = true;
		Horn.InheritedClassPath = FTopLevelAssetPath(TEXT("/Temp/Shapes.HornA"));
		Horn.ClassPath = FTopLevelAssetPath(TEXT("/Temp/Shapes.HornB"));

		Read::FEntityInheritanceLevelsReport::FLevel& Lite = Records.Levels.AddDefaulted_GetRef();
		Lite.Kind = Read::EInheritanceLevelKind::Prefab;
		Lite.DisplayName = TEXT("P_TruckLite");
		Lite.ObjectPath = FSoftObjectPath(TEXT("/Temp/P_TruckLite.Default__P_TruckLite_C"));
		Lite.PackageName = TEXT("/Temp/P_TruckLite");
		Lite.Composed.Emplace();
		Lite.bComponentOperationsRead = true;
		Lite.Composed->Components.Add(TEXT("Body"), MakeBody(13, false)).StaleFields.Add(FEntityMetaDataRecordPath::Parse(TEXT("CastShadow")));
		Lite.Composed->Components.Add(TEXT("Headlight"), MakeBody(0, true));
		Lite.Composed->Components.Add(TEXT("Siren"), MakeBody(0, true, TEXT("/Temp/Shapes.Siren")));
		Lite.Composed->Components.Add(TEXT("Horn"), MakeBody(0, true, TEXT("/Temp/Shapes.HornA")));
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& LiteBody = Lite.Components.Add(TEXT("Body"));
		LiteBody.Operation = EOverriddenPropertyOperation::Modified;
		LiteBody.SetPaths.Add(MakeWritten(TEXT("TranslucencySortPriority")));
		LiteBody.SetPaths.Add(MakeWritten(TEXT("CastShadow")));
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Siren = Lite.Components.Add(TEXT("Siren"));
		Siren.Operation = EOverriddenPropertyOperation::Add;
		Siren.ClassPath = FTopLevelAssetPath(TEXT("/Temp/Shapes.Siren"));

		Read::FEntityInheritanceLevelsReport::FLevel& Truck = Records.Levels.AddDefaulted_GetRef();
		Truck.Kind = Read::EInheritanceLevelKind::Prefab;
		Truck.DisplayName = TEXT("P_Truck");
		Truck.ObjectPath = FSoftObjectPath(TEXT("/Temp/P_Truck.Default__P_Truck_C"));
		Truck.PackageName = TEXT("/Temp/P_Truck");
		Truck.Composed.Emplace();
		Truck.bComponentOperationsRead = false;
		Truck.Composed->Components.Add(TEXT("Body"), MakeBody(0, true));
		Truck.Composed->Components.Add(TEXT("Headlight"), MakeBody(0, true));
		Truck.Composed->Components.Add(TEXT("Horn"), MakeBody(0, true, TEXT("/Temp/Shapes.HornA")));
		return Records;
	}

	/**
	 * Sets the double at the end of InVerseNames (each a field's Verse name, outermost first) in InOutValue, a struct of type InType, and writes the
	 * path of the fields' own names to OutPath ("<field>.<field>..."). False when a name is not found or the last field is not a double.
	 */
	static bool SetVerseDouble(const UStruct& InType, TConstArrayView<const TCHAR*> InVerseNames, double InNewValue, void* InOutValue, FString& OutPath)
	{
		const UStruct* Current = &InType;
		void* Memory = InOutValue;
		OutPath.Reset();
		for (int32 Index = 0; Index < InVerseNames.Num(); ++Index)
		{
			const FProperty* Found = nullptr;
			for (TFieldIterator<FProperty> It(Current); It && Found == nullptr; ++It)
			{
				if (Rules::GetVerseNameOfRecordKey(It->GetFName()) == FName(InVerseNames[Index]))
				{
					Found = *It;
				}
			}
			if (Found == nullptr)
			{
				return false;
			}
			OutPath = OutPath.IsEmpty() ? Found->GetName() : OutPath + TEXT(".") + Found->GetName();
			Memory = Found->ContainerPtrToValuePtr<void>(Memory);
			if (Index == InVerseNames.Num() - 1)
			{
				const FDoubleProperty* Double = CastField<FDoubleProperty>(Found);
				if (Double == nullptr)
				{
					return false;
				}
				Double->SetPropertyValue(Memory, InNewValue);
				return true;
			}
			const FStructProperty* StructField = CastField<FStructProperty>(Found);
			if (StructField == nullptr || StructField->Struct == nullptr)
			{
				return false;
			}
			Current = StructField->Struct;
		}
		return false;
	}

	/** The name of the reader FScopedFlatValuesReader registers, and of the component the records of MakeFlatValuesRecords hold. */
	static const TCHAR* FlatReaderName = TEXT("ViewerTestFlatValues");
	static const TCHAR* FlatComponentName = TEXT("Flat");

	/**
	 * While alive: a component reader of FEntityMetaDataViewerTestFlatValues that reads the component named FlatComponentName of any record
	 * as the same values (Titled: Body = "a", Glass = "b"; Untitled: one entry X = "c"; Scalars: Roughness = 0.5; Nested.Transform: a
	 * translation of 1, 2, 3), except Body's value, read from the component's payload when it is an FEntityMetaDataViewerTestFlatEntry, and
	 * Roughness, which the payload entry's Title changes: "Rough" makes it 0.75, "WithoutRoughness" leaves it out of Scalars.
	 */
	struct FScopedFlatValuesReader
	{
		FScopedFlatValuesReader()
		{
			Read::FComponentReader Reader;
			Reader.Name = FName(FlatReaderName);
			Reader.GetValuesStruct = []() -> const UScriptStruct* { return FEntityMetaDataViewerTestFlatValues::StaticStruct(); };
			Reader.FindComponent = [](const FEntityMetaDataComposedRecord& InRecord) { return InRecord.Components.Find(FName(FlatComponentName)); };
			Reader.Read = [](const FEntityMetaDataComposedRecord& InRecord, void* OutValues, TArray<FName>* OutStaleSources)
			{
				auto MakeEntry = [](const TCHAR* InTitle, const TCHAR* InValue)
				{
					FEntityMetaDataViewerTestFlatEntry Entry;
					Entry.Title = FName(InTitle);
					Entry.Value = InValue;
					return Entry;
				};
				FEntityMetaDataViewerTestFlatValues& Values = *static_cast<FEntityMetaDataViewerTestFlatValues*>(OutValues);
				const FEntityMetaDataComposedComponent* Component = InRecord.Components.Find(FName(FlatComponentName));
				const FEntityMetaDataViewerTestFlatEntry* Body = Component != nullptr ? Component->Payload.GetPtr<FEntityMetaDataViewerTestFlatEntry>() : nullptr;
				Values.Titled.Add(MakeEntry(TEXT("Body"), Body != nullptr ? *Body->Value : TEXT("a")));
				Values.Titled.Add(MakeEntry(TEXT("Glass"), TEXT("b")));
				Values.Untitled.Add(MakeEntry(TEXT("X"), TEXT("c")));
				if (Body == nullptr || Body->Title != FName(TEXT("WithoutRoughness")))
				{
					Values.Scalars.Add(FName(TEXT("Roughness")), Body != nullptr && Body->Title == FName(TEXT("Rough")) ? 0.75 : 0.5);
				}
				Values.Nested.Transform.SetTranslation(FVector(1.0, 2.0, 3.0));
				return true;
			};
			Read::RegisterComponentReader(MoveTemp(Reader));
		}

		~FScopedFlatValuesReader()
		{
			Tests::Hooks::UnregisterComponentReader(FName(FlatReaderName));
		}

		UE_NONCOPYABLE(FScopedFlatValuesReader);
	};

	/**
	 * Records of an entity Truck_1 with the component FlatComponentName over three levels: Truck_1 (InNearestOperation on the component: None
	 * leaves it untouched, Remove removes it there), P_Truck (does not touch it) and P_TruckBase (adds it).
	 */
	static Read::FEntityInheritanceLevelsReport MakeFlatValuesRecords(EOverriddenPropertyOperation InNearestOperation)
	{
		const FName Name(FlatComponentName);
		Read::FEntityInheritanceLevelsReport Records;
		Records.EntityPath = FSoftObjectPath(TEXT("/Temp/M.M:PersistentLevel.Truck_1"));
		Records.Composed.Emplace();
		Records.EntityReadResult.Status = Read::EReadStatus::Valid;
		if (InNearestOperation != EOverriddenPropertyOperation::Remove)
		{
			Records.Composed->Components.Add(Name);
			Records.ComponentReadResults.Add(Name).Status = Read::EReadStatus::Valid;
		}
		Records.ClassDefaults.Components.Add(Name);
		const TCHAR* LevelNames[] = { TEXT("Truck_1"), TEXT("P_Truck"), TEXT("P_TruckBase") };
		const EOverriddenPropertyOperation Operations[] = { InNearestOperation, EOverriddenPropertyOperation::None, EOverriddenPropertyOperation::Add };
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Read::FEntityInheritanceLevelsReport::FLevel& Level = Records.Levels.AddDefaulted_GetRef();
			Level.Kind = Index == 0 ? Read::EInheritanceLevelKind::Instance : Read::EInheritanceLevelKind::Prefab;
			Level.DisplayName = LevelNames[Index];
			Level.Composed.Emplace();
			Level.bComponentOperationsRead = true;
			if (Index != 0 || InNearestOperation != EOverriddenPropertyOperation::Remove)
			{
				Level.Composed->Components.Add(Name);
			}
			if (Operations[Index] == EOverriddenPropertyOperation::Remove)
			{
				Level.ComponentRemovals.Add(Name);
			}
			else if (Operations[Index] != EOverriddenPropertyOperation::None)
			{
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Touched = Level.Components.Add(Name);
				Touched.Operation = Operations[Index];
			}
		}
		return Records;
	}

	/** The name of the transform component of MakeTransformRecords. */
	static const TCHAR* TransformName = TEXT("transform_component_0");

	/**
	 * Hand-made level records of an entity with one component of the real transform_component class, so that the readers build its
	 * FEntityMetaDataTransformComponentValues. Each value starts from the class's defaults (Record::GetDefaultsLevel).
	 *
	 * The names: a prefab P_Truck, and Truck_1, an instance of P_Truck placed in a map M, created at its level. What each level does with
	 * the component transform_component_0:
	 * - Truck_1 moves it to 1600 on X (writes the local transform's Translation).
	 * - P_Truck adds it and moves it to 100 on X (writes the same value).
	 * The class defaults: 0 on X.
	 *
	 * OutWrittenPath: the payload path both levels write (the local transform's Translation). False when the class has no recorded values,
	 * or its payload has no translation to set.
	 */
	static bool MakeTransformRecords(Read::FEntityInheritanceLevelsReport& OutRecords, FString& OutWrittenPath)
	{
		UClass* Class = verse::transform_component::StaticClass();
		const Record::FComponentLevel* Defaults = Class != nullptr ? Record::GetDefaultsLevel(*Class) : nullptr;
		if (Defaults == nullptr || !Defaults->Header.IsSet() || Defaults->Payload.GetScriptStruct() == nullptr)
		{
			return false;
		}
		bool bSet = true;
		auto MakeComponent = [Class, Defaults, &bSet, &OutWrittenPath](double X)
		{
			FEntityMetaDataComposedComponent Component;
			Component.ClassPath = FTopLevelAssetPath(*Class->GetPathName());
			Component.Class = Class;
			Component.Header = Defaults->Header;
			Component.Payload = Defaults->Payload;
			FString Path;
			bSet &= SetVerseDouble(*Component.Payload.GetScriptStruct(), { TEXT("LocalTransformInternal"), TEXT("Translation"), TEXT("Forward") }, X, Component.Payload.GetMutableMemory(), Path);
			// The written path ends at the translation, the value the levels write whole
			OutWrittenPath = Path.Left(Path.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromEnd));
			return Component;
		};

		Read::FEntityInheritanceLevelsReport& Records = OutRecords;
		Records = Read::FEntityInheritanceLevelsReport();
		Records.EntityPath = FSoftObjectPath(TEXT("/Temp/M.M:PersistentLevel.Truck_1"));
		Records.Composed.Emplace();
		Records.EntityReadResult.Status = Read::EReadStatus::Valid;
		Records.Composed->Components.Add(TransformName, MakeComponent(1600.0));
		Records.ComponentReadResults.Add(TransformName).Status = Read::EReadStatus::Valid;
		Records.ClassDefaults.Components.Add(TransformName, MakeComponent(0.0));

		const FEntityMetaDataRecordPath WrittenPath = FEntityMetaDataRecordPath::Parse(OutWrittenPath);
		Read::FEntityInheritanceLevelsReport::FLevel& Instance = Records.Levels.AddDefaulted_GetRef();
		Instance.Kind = Read::EInheritanceLevelKind::Instance;
		Instance.DisplayName = TEXT("Truck_1");
		Instance.bCreatedAtThisLevel = true;
		Instance.bComponentOperationsRead = true;
		Instance.Composed = *Records.Composed;
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Moved = Instance.Components.Add(TransformName);
		Moved.Operation = EOverriddenPropertyOperation::Modified;
		Moved.SetPaths.Add(
		{
			.Path = WrittenPath,
		});

		Read::FEntityInheritanceLevelsReport::FLevel& Prefab = Records.Levels.AddDefaulted_GetRef();
		Prefab.Kind = Read::EInheritanceLevelKind::Prefab;
		Prefab.DisplayName = TEXT("P_Truck");
		Prefab.Composed.Emplace();
		Prefab.bComponentOperationsRead = true;
		Prefab.Composed->Components.Add(TransformName, MakeComponent(100.0));
		Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Added = Prefab.Components.Add(TransformName);
		Added.Operation = EOverriddenPropertyOperation::Add;
		Added.ClassPath = FTopLevelAssetPath(*Class->GetPathName());
		Added.SetPaths.Add(
		{
			.Path = WrittenPath,
		});
		return bSet && !OutWrittenPath.IsEmpty();
	}

	/** The grid options of the Saved records view, which holds the Property rows (the Result view is the default). */
	static Editor::Viewer::FGridOptions MakeSavedRecordsOptions()
	{
		Editor::Viewer::FGridOptions Options;
		Options.View = Editor::Viewer::EGridView::SavedRecords;
		return Options;
	}

	/** The row of InRows (at any depth) whose label is InLabel, or null. */
	static TSharedPtr<Editor::Viewer::FGridRow> FindRowPtr(const TArray<TSharedPtr<Editor::Viewer::FGridRow>>& InRows, const FString& InLabel)
	{
		for (const TSharedPtr<Editor::Viewer::FGridRow>& Row : InRows)
		{
			if (Row->Label.ToString() == InLabel)
			{
				return Row;
			}
			if (TSharedPtr<Editor::Viewer::FGridRow> Found = FindRowPtr(Row->Children, InLabel))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Whether InRow has a child (at any depth) whose label starts with InText. */
	static bool HasChildLabel(const Editor::Viewer::FGridRow& InRow, const FString& InText)
	{
		for (const TSharedPtr<Editor::Viewer::FGridRow>& Child : InRow.Children)
		{
			if (Child->Label.ToString().StartsWith(InText) || HasChildLabel(*Child, InText))
			{
				return true;
			}
		}
		return false;
	}

	BEGIN_DEFINE_SPEC(FEntityMetaDataViewerSpec, "SceneGraph.EntityMetaData.Viewer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		/**
		 * Turns SceneGraph.EntityMetaData.Enabled on and creates the subsystems on the editor and the loaded worlds, unless they
		 * already exist. DisableSubsystems undoes what EnableSubsystems did: the variable gets back its value and priority, so a false
		 * set with code priority over a true set with a lower priority is false again. A value set with a higher priority than code (from
		 * the console) is left alone.
		 */
		void EnableSubsystems();
		void DisableSubsystems();
		bool bSubsystemsEnabledByTest = false;
		bool bPreviousEnabled = false;
		EConsoleVariableFlags PreviousEnabledSetBy = ECVF_SetByConstructor;
	END_DEFINE_SPEC(FEntityMetaDataViewerSpec)

	void FEntityMetaDataViewerSpec::EnableSubsystems()
	{
		if (IsEnabled())
		{
			return;
		}

		IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled"));
		if (!TestNotNull(TEXT("SceneGraph.EntityMetaData.Enabled is registered"), EnabledCVar))
		{
			return;
		}

		bPreviousEnabled = EnabledCVar->GetBool();
		PreviousEnabledSetBy = (EConsoleVariableFlags)(EnabledCVar->GetFlags() & ECVF_SetByMask);
		if (PreviousEnabledSetBy > ECVF_SetByCode)
		{
			return;
		}

		// Creates the class and world metadata, then the resolved entity tree (UE::EntityMetaData::OnEnabledChanged)
		EnabledCVar->Set(true, ECVF_SetByCode);
		bSubsystemsEnabledByTest = true;
	}

	void FEntityMetaDataViewerSpec::DisableSubsystems()
	{
		if (!bSubsystemsEnabledByTest)
		{
			return;
		}

		bSubsystemsEnabledByTest = false;
		// Removes the resolved entity tree, then the world and class metadata (UE::EntityMetaData::OnEnabledChanged)
		IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled"));
		if (EnabledCVar == nullptr)
		{
			return;
		}

		if (PreviousEnabledSetBy < ECVF_SetByCode)
		{
			// Removing the code priority value gives the variable back the value and priority of the highest one remaining
			EnabledCVar->Unset(ECVF_SetByCode);

			// A variable without priority history (a delegated one) ignores Unset: put the value back at code priority instead
			if ((EnabledCVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode)
			{
				EnabledCVar->Set(bPreviousEnabled, ECVF_SetByCode);
			}
		}
		else
		{
			// Code priority holds a single value, which EnableSubsystems replaced: put it back
			EnabledCVar->Set(bPreviousEnabled, ECVF_SetByCode);
		}
	}

	void FEntityMetaDataViewerSpec::Define()
	{
		Describe("FEntityMetaDataTreeModel", [this]()
		{
			It("MirrorsTheStoreTree", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());

				Editor::Viewer::FEntityMetaDataTreeModel Model;
				BuildModel(Store, Model);
				TestEqual(TEXT("One item per entity"), Model.Num(), Store.Num());
				TestEqual(TEXT("Nothing filtered out"), Model.NumFiltered(), Store.Num());
				if (!TestEqual(TEXT("The level entity is the only root"), Model.GetFilteredRoots().Num(), 1))
				{
					return;
				}

				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> X = Model.FindItem(FSoftObjectPath(XPath));
				if (!TestNotNull(TEXT("A"), A.Get()) || !TestNotNull(TEXT("X"), X.Get()))
				{
					return;
				}
				TestTrue(TEXT("A is under the level entity"), HasChild(*Model.GetFilteredRoots()[0], APath));
				TestTrue(TEXT("B is under A"), HasChild(*A, BPath));
				TestTrue(TEXT("X is under A, across packages"), HasChild(*A, XPath));
				TestTrue(TEXT("X knows its parent"), X->Parent.Pin() == A);
				TestEqual(TEXT("A's name"), A->Name, FName(TEXT("A")));
				TestEqual(TEXT("A's class"), A->ClassPath, FTopLevelAssetPath(PrefabClass));
				TestEqual(TEXT("A's package"), A->PackageName, FName(WorldPackage));
				TestEqual(TEXT("A's metadata"), A->NumMetadataStructs, 1);
				TestTrue(TEXT("A owns external children"), A->bHasExternalChildren);
				TestTrue(TEXT("X is saved externally"), X->bExternalPackage);
				TestEqual(TEXT("X's package"), X->PackageName, FName(ExternalPackage));
				TestFalse(TEXT("Read from files, not gathered live"), A->bGatheredLive);
			});

			// A record the resolved tree leaves out (here B, flagged TemplateChildMissing as compose flags a child whose template child is gone):
			// listed only with the option, under its store parent, marked; counted either way
			It("ListsSavedRecordsLoadingDoesNotCreate", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				Store.AddEntityIssue(Store.FindEntity(FSoftObjectPath(BPath)), EIssue::TemplateChildMissing);
				Read::FResolvedEntityTree Tree(Store, nullptr);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				Model.Build(Tree);
				TestNull(TEXT("Off: B is not listed"), Model.FindItem(FSoftObjectPath(BPath)).Get());
				TestEqual(TEXT("Off: B counted"), Model.NumStoreEntitiesNotCreated(), 1);
				Editor::Viewer::FTreeOptions Options;
				Options.bShowStoreEntitiesNotCreated = true;
				Model.Build(Tree, Options);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> B = Model.FindItem(FSoftObjectPath(BPath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				if (!TestTrue(TEXT("On: B is listed"), B.IsValid() && A.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("On: B is marked as not created on load"), B->bNotCreated && B->NotCreatedIssues == EIssue::TemplateChildMissing && !B->Node.IsSet());
				TestTrue(TEXT("On: B is under A"), B->Parent.Pin() == A && HasChild(*A, BPath));
				TestTrue(TEXT("On: B keeps its record"), B->StoreEntityId == Store.FindEntity(FSoftObjectPath(BPath)));
				TestEqual(TEXT("On: one more item"), Model.Num(), Store.Num());
			});

			// X, saved in its own package under A, is flagged TemplateChildMissing, so it is listed as not created under A's item. The world
			// package is then saved without A and B: A's item goes, and X's item, whose record is still not created, is the same object after
			// the change (its expansion and selection are kept), listed again under its store parent
			It("KeepsANotCreatedItemWhenItsParentItemGoes", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				Store.AddEntityIssue(Store.FindEntity(FSoftObjectPath(XPath)), EIssue::TemplateChildMissing);
				Read::FResolvedEntityTree Tree(Store, nullptr);
				FollowAnnouncements(Store, Tree);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FTreeOptions Options;
				Options.bShowStoreEntitiesNotCreated = true;
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				Model.Build(Tree, Options);
				Tree.OnChanged().AddLambda([&Model, &Options](const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
				{
					Model.ApplyTreeChanges(InTree, InChanges, Options);
				});
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> XBefore = Model.FindItem(FSoftObjectPath(XPath));
				if (!TestTrue(TEXT("X is listed as not created under A"), XBefore.IsValid() && XBefore->bNotCreated && XBefore->Parent.Pin() == Model.FindItem(FSoftObjectPath(APath))))
				{
					return;
				}

				FPackageContents World = MakeWorld();
				World.Entities.SetNum(1);
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				ApplyToTree(Store, Changes, Tree);
				TestNull(TEXT("A's item is gone"), Model.FindItem(FSoftObjectPath(APath)).Get());
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> XAfter = Model.FindItem(FSoftObjectPath(XPath));
				TestTrue(TEXT("X's item is the same object"), XAfter.IsValid() && XAfter == XBefore);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> XParent = XAfter.IsValid() ? XAfter->Parent.Pin() : nullptr;
				TestTrue(TEXT("X is listed again, under its store parent or as a root"), XAfter.IsValid() && (XParent.IsValid() ? XParent->Children.Contains(XAfter) : Model.GetFilteredRoots().Contains(XAfter)));
			});

			It("TellsCreatedFromInheritedEntities", [this]()
			{
				// A's record says A was created at its own level; B's record says B is inherited; X has no record
				FPackageContents World = MakeWorld();
				FEntityMetaDataSavedRecord Created;
				Created.bCreatedAtThisLevel = true;
				World.Entities[1].Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Created);
				World.Entities[2].Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(FEntityMetaDataSavedRecord());
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				Store.ApplyPackage(MakeExternal());
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				BuildModel(Store, Model);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> B = Model.FindItem(FSoftObjectPath(BPath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> X = Model.FindItem(FSoftObjectPath(XPath));
				if (!TestTrue(TEXT("A, B and X"), A.IsValid() && B.IsValid() && X.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("A: created at its level (its record says so)"), A->bCreatedAtThisLevel);
				TestFalse(TEXT("B: inherited (its record says so)"), B->bCreatedAtThisLevel);
				TestFalse(TEXT("X: no record, inherited"), X->bCreatedAtThisLevel);
				TestTrue(TEXT("A and B have a saved record of their own, X has none"), A->bHasSavedRecord && B->bHasSavedRecord && !X->bHasSavedRecord);
				TestFalse(TEXT("Nothing removed: no level removed a child"), A->bRemoved || B->bRemoved || X->bRemoved);
			});

			It("FiltersByPathOrClassKeepingAncestors", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				BuildModel(Store, Model);

				Model.SetFilterText(TEXT("A.B"));
				TestEqual(TEXT("B and its ancestors"), Model.NumFiltered(), 3);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> X = Model.FindItem(FSoftObjectPath(XPath));
				if (!TestTrue(TEXT("A and X are in the model"), A.IsValid() && X.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("B is kept"), HasChild(*A, BPath));
				TestFalse(TEXT("X is filtered out"), HasChild(*A, XPath));
				TestTrue(TEXT("A passes for its descendant"), A->bPassesFilter);
				TestFalse(TEXT("X is marked hidden"), X->bPassesFilter);

				Model.SetFilterText(TEXT("prefab_c"));
				TestEqual(TEXT("A by its class, case-insensitively, and the level entity"), Model.NumFiltered(), 2);
				TestTrue(TEXT("A's children do not match"), A->FilteredChildren.IsEmpty());

				Model.SetFilterText(TEXT("NoSuchEntity"));
				TestEqual(TEXT("Nothing matches"), Model.NumFiltered(), 0);
				TestTrue(TEXT("No roots"), Model.GetFilteredRoots().IsEmpty());

				Model.SetFilterText(FString());
				TestEqual(TEXT("Everything is back"), Model.NumFiltered(), Store.Num());
				TestTrue(TEXT("X is shown again"), Model.FindItem(FSoftObjectPath(XPath))->bPassesFilter);
			});

			It("FollowsStoreUpdatesAndKeepsTheFilter", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				// The tree follows the store as the world's tree follows the world's store, and the model applies each of the tree's change sets
				Read::FResolvedEntityTree Tree(Store, nullptr);
				Store.OnChanging().AddLambda([&Tree](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& InPending)
				{
					Read::FResolvedEntityTreeOwnerAccess::OnStoreChanging(Tree, InStore, InPending);
				});
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				Model.Build(Tree);
				Tree.OnChanged().AddLambda([&Model](const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
				{
					Model.ApplyTreeChanges(InTree, InChanges);
				});
				Model.SetFilterText(TEXT(".X"));
				TestEqual(TEXT("X and its ancestors"), Model.NumFiltered(), 3);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));

				FEntityMetaDataChanges Changes;
				Store.RemovePackage(FName(ExternalPackage), &Changes);
				Read::FResolvedEntityTreeOwnerAccess::OnStoreChanged(Tree, Store, Changes);
				Tree.FlushPendingChanges();
				TestNull(TEXT("X is gone"), Model.FindItem(FSoftObjectPath(XPath)).Get());
				TestEqual(TEXT("Three entities left"), Model.Num(), 3);
				TestTrue(TEXT("A's item is kept: the same object"), A.IsValid() && Model.FindItem(FSoftObjectPath(APath)) == A);
				TestEqual(TEXT("The filter still applies"), Model.GetFilterText(), FString(TEXT(".X")));
				TestEqual(TEXT("Nothing matches it anymore"), Model.NumFiltered(), 0);

				// X back: its item at its place under A; A changed in place keeps its item object
				Store.ApplyPackage(MakeExternal(), &Changes);
				Read::FResolvedEntityTreeOwnerAccess::OnStoreChanged(Tree, Store, Changes);
				Tree.FlushPendingChanges();
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> X = Model.FindItem(FSoftObjectPath(XPath));
				TestTrue(TEXT("X is back under A"), X.IsValid() && X->Parent.Pin() == A && HasChild(*A, XPath));
				TestEqual(TEXT("Four entities"), Model.Num(), 4);
				TestTrue(TEXT("A's item is still the same object"), Model.FindItem(FSoftObjectPath(APath)) == A);
			});

			It("SortsByNameAsTheOutliner", [this]()
			{
				// Children of the level entity gathered in this order: b, a10, Cab with a unique suffix, A, a2, Cab with another unique suffix.
				// The Outliner's order: case-insensitive, numbers by value, the unique suffix left out, equal names by their full names
				const FString CabX = MakeUniversallyUniqueObjectName(GetTransientPackage(), TEXT("Cab")).ToString();
				const FString CabY = MakeUniversallyUniqueObjectName(GetTransientPackage(), TEXT("Cab")).ToString();
				const TArray<FString> Gathered = { TEXT("b"), TEXT("a10"), CabX, TEXT("A"), TEXT("a2"), CabY };
				FPackageContents World;
				World.PackageName = FName(WorldPackage);
				AddEntity(World, LevelPath);
				for (const FString& Name : Gathered)
				{
					AddEntity(World, *(FString(LevelPath) + TEXT(".") + Name));
				}
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				BuildModel(Store, Model);
				if (!TestEqual(TEXT("One root"), Model.GetFilteredRoots().Num(), 1))
				{
					return;
				}
				TArray<FString> Order;
				for (const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem>& Child : Model.GetFilteredRoots()[0]->FilteredChildren)
				{
					Order.Add(Child->Name.ToString());
				}
				const FString& FirstCab = CabX.Compare(CabY, ESearchCase::CaseSensitive) < 0 ? CabX : CabY;
				const FString& SecondCab = &FirstCab == &CabX ? CabY : CabX;
				const TArray<FString> Expected = { TEXT("A"), TEXT("a2"), TEXT("a10"), TEXT("b"), FirstCab, SecondCab };
				TestEqual(TEXT("Sorted as the Outliner sorts entities"), FString::Join(Order, TEXT(", ")), FString::Join(Expected, TEXT(", ")));
			});

			// The level entity's children b, a10 and Cab (with a unique suffix) are in the world package when the model is built; A, a2 and another
			// Cab are saved later in a package of their own: Apply inserts each new item at its place, which must be the order Build gives
			It("InsertsNewItemsInTheOrderBuildGives", [this]()
			{
				const FString CabX = MakeUniversallyUniqueObjectName(GetTransientPackage(), TEXT("Cab")).ToString();
				const FString CabY = MakeUniversallyUniqueObjectName(GetTransientPackage(), TEXT("Cab")).ToString();
				FPackageContents World;
				World.PackageName = FName(WorldPackage);
				AddEntity(World, LevelPath);
				for (const FString& Name : { FString(TEXT("b")), FString(TEXT("a10")), CabX })
				{
					AddEntity(World, *(FString(LevelPath) + TEXT(".") + Name));
				}
				FPackageContents Later;
				Later.PackageName = FName(ExternalPackage);
				for (const FString& Name : { FString(TEXT("A")), FString(TEXT("a2")), CabY })
				{
					AddEntity(Later, *(FString(LevelPath) + TEXT(".") + Name)).bExternalPackage = true;
				}
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				Read::FResolvedEntityTree Tree(Store, nullptr);
				FollowAnnouncements(Store, Tree);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FEntityMetaDataTreeModel Applied;
				Applied.Build(Tree);
				Tree.OnChanged().AddLambda([&Applied](const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
				{
					Applied.ApplyTreeChanges(InTree, InChanges);
				});
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(Later, &Changes);
				ApplyToTree(Store, Changes, Tree);
				Editor::Viewer::FEntityMetaDataTreeModel Built;
				Built.Build(Tree);
				if (!TestTrue(TEXT("One root each"), Applied.GetFilteredRoots().Num() == 1 && Built.GetFilteredRoots().Num() == 1))
				{
					return;
				}
				TestEqual(TEXT("Six children after the change set"), Applied.GetFilteredRoots()[0]->Children.Num(), 6);
				TestEqual(TEXT("The inserted items in the order Build gives"), JoinChildNames(*Applied.GetFilteredRoots()[0]), JoinChildNames(*Built.GetFilteredRoots()[0]));
			});

			// B is a record the resolved tree leaves out (TemplateChildMissing), listed with the option on. A change set that does not reach B keeps
			// B's item (its expansion and selection stay); B getting its node back gives B one item, its node's, and no row is left behind
			It("KeepsRecordsNotCreatedAcrossChangeSets", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				const FEntityMetaDataId BId = Store.FindEntity(FSoftObjectPath(BPath));
				Store.AddEntityIssue(BId, EIssue::TemplateChildMissing);
				Read::FResolvedEntityTree Tree(Store, nullptr);
				FollowAnnouncements(Store, Tree);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FTreeOptions Options;
				Options.bShowStoreEntitiesNotCreated = true;
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				Model.Build(Tree, Options);
				Tree.OnChanged().AddLambda([&Model, &Options](const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges)
				{
					Model.ApplyTreeChanges(InTree, InChanges, Options);
				});
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> NotCreatedB = Model.FindNotCreatedItem(BId);
				if (!TestTrue(TEXT("B listed as not created"), NotCreatedB.IsValid() && NotCreatedB->bNotCreated))
				{
					return;
				}

				// X's package deleted: a change set that does not name B
				FEntityMetaDataChanges Changes;
				Store.RemovePackage(FName(ExternalPackage), &Changes);
				ApplyToTree(Store, Changes, Tree);
				TestNull(TEXT("X is gone"), Model.FindItem(FSoftObjectPath(XPath)).Get());
				TestTrue(TEXT("B's item kept: the same object"), Model.FindNotCreatedItem(BId) == NotCreatedB && Model.Contains(NotCreatedB));

				// B's template child back: compose clears the issue and reports B updated
				Store.ClearEntityIssues(BId, EIssue::TemplateChildMissing);
				FEntityMetaDataChanges Updated;
				Updated.Updated.Add(BId);
				ApplyToTree(Store, Updated, Tree);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> B = Model.FindItem(FSoftObjectPath(BPath));
				if (!TestTrue(TEXT("A and B"), A.IsValid() && B.IsValid()))
				{
					return;
				}
				TestEqual(TEXT("One B under A, no row left behind"), JoinChildNames(*A), FString(TEXT("B")));
				TestTrue(TEXT("B's item is its node's"), !B->bNotCreated && B->Node.IsSet() && Tree.GetStoreEntityId(B->Node) == BId);
				TestNull(TEXT("B no longer listed as not created"), Model.FindNotCreatedItem(BId).Get());
				TestFalse(TEXT("The not-created item is out of the model"), Model.Contains(NotCreatedB));
				TestEqual(TEXT("No record left that loading does not create"), Model.NumStoreEntitiesNotCreated(), 0);
				TestEqual(TEXT("One item per entity"), Model.Num(), Store.Num());
			});

			// B's own record removes C, which B's package also saves, with C's child D: a hand-made state (real content reaches the same clash with a
			// child saved in its own package next to the removal placeholder that names it, or with a template-only child of the same name). The
			// tree lists the removed child C at B.C and leaves the record C out. With the option on, the record C is listed too, under B, by its
			// record, with D under it; each item reads its record through itself, never through the path
			It("ListsARecordNotCreatedWhosePathAnotherItemHas", [this]()
			{
				const FString B = FString(LevelPath) + TEXT(".B");
				const FString C = B + TEXT(".C");
				const FString D = C + TEXT(".D");
				FPackageContents World;
				World.PackageName = FName(WorldPackage);
				AddEntity(World, LevelPath);
				FEntityMetaDataSavedRecord Removing;
				Removing.Decoded.RemovedEntities.Add(FName(TEXT("C")));
				AddEntity(World, *B).Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Removing);
				AddEntity(World, *C);
				AddEntity(World, *D);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				Read::FResolvedEntityTree Tree(Store, nullptr);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				Editor::Viewer::FTreeOptions Options;
				Options.bShowStoreEntitiesNotCreated = true;
				Editor::Viewer::FEntityMetaDataTreeModel Model;
				Model.Build(Tree, Options);
				const FEntityMetaDataId BId = Store.FindEntity(FSoftObjectPath(B));
				const FEntityMetaDataId CId = Store.FindEntity(FSoftObjectPath(C));
				const FEntityMetaDataId DId = Store.FindEntity(FSoftObjectPath(D));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> BItem = Model.FindItem(FSoftObjectPath(B));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> AtPath = Model.FindItem(FSoftObjectPath(C));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> CItem = Model.FindNotCreatedItem(CId);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> DItem = Model.FindNotCreatedItem(DId);
				TestFalse(TEXT("The record C has no node"), Tree.FindByStoreEntity(CId).IsSet());
				if (!TestTrue(TEXT("B, the removed child at B.C, C and D"), BItem.IsValid() && AtPath.IsValid() && CItem.IsValid() && DItem.IsValid()))
				{
					return;
				}
				TestTrue(TEXT("The removed child holds the path"), AtPath->bRemoved && AtPath != CItem);
				TestTrue(TEXT("C found by its path among the records not created, although the removed child is the item listed there"), Model.FindNotCreatedItem(FSoftObjectPath(C)) == CItem);
				TestFalse(TEXT("No record not created at B's path: B has a node"), Model.FindNotCreatedItem(FSoftObjectPath(B)).IsValid());
				TestTrue(TEXT("C listed under B, by its record"), CItem->bNotCreated && CItem->Parent.Pin() == BItem && BItem->Children.Contains(CItem));
				TestTrue(TEXT("D under C, not a root"), DItem->Parent.Pin() == CItem && CItem->Children.Contains(DItem));
				TestEqual(TEXT("The level entity is the only root"), Model.GetFilteredRoots().Num(), 1);
				TestFalse(TEXT("The removed child reads no record"), Editor::Viewer::FEntityMetaDataTreeModel::GetStoreEntityId(Tree, *AtPath).IsSet());
				TestTrue(TEXT("C reads its own record"), Editor::Viewer::FEntityMetaDataTreeModel::GetStoreEntityId(Tree, *CItem) == CId);
				TestTrue(TEXT("B reads its record through its node"), Editor::Viewer::FEntityMetaDataTreeModel::GetStoreEntityId(Tree, *BItem) == BId);
				TestEqual(TEXT("Every item counted: two nodes, a removed child, two records not created"), Model.Num(), 5);
				TestEqual(TEXT("Two records not created, listed"), Model.NumNotCreatedItems(), 2);
			});
		});

		Describe("FEntityMetaDataEventLog", [this]()
		{
			It("DescribesEveryKindOfStoreChange", [this]()
			{
				FEntityMetaDataStore Store;
				Editor::Viewer::FEntityMetaDataEventLog Log;
				Store.OnChanging().AddRaw(&Log, &Editor::Viewer::FEntityMetaDataEventLog::HandleStoreChanging);
				auto Apply = [&Store, &Log](const FPackageContents& Contents)
				{
					FEntityMetaDataChanges Changes;
					Store.ApplyPackage(Contents, &Changes);
					Log.HandleStoreChanged(Store, Changes);
				};

				Apply(MakeWorld());
				Apply(MakeExternal());
				if (!TestEqual(TEXT("One event per change"), Log.GetEvents().Num(), 2))
				{
					return;
				}
				const Editor::Viewer::FEntityMetaDataEvent& Added = *Log.GetEvents()[0];
				TestEqual(TEXT("A store change"), Added.Kind, Editor::Viewer::EEntityMetaDataEventKind::StoreChanged);
				TestTrue(TEXT("Counts in the summary"), Added.Summary.StartsWith(TEXT("3 added, 0 updated, 0 reparented, 0 removed")));
				TestTrue(TEXT("The package and how it was read"), Added.Summary.Contains(TEXT("/Temp/EntityMetaDataViewerTest (read from file)")));
				TestTrue(TEXT("A's addition, with its class"), HasLine(Added, APath, TEXT("Prefab_C")));
				TestTrue(TEXT("A's addition, with its parent"), HasLine(Added, APath, FString::Printf(TEXT("parent %s"), LevelPath)));
				TestTrue(TEXT("A's addition, with its metadata"), HasLine(Added, APath, TEXT("EntityMetaDataViewerTestValue: ")));

				// A moves, B is no longer saved
				FPackageContents Changed = MakeWorld();
				Changed.Entities[1].Metadata[0].Value.GetMutable<FEntityMetaDataViewerTestValue>().LocalTransform = FTransform(FVector(4.0, 5.0, 6.0));
				Changed.Entities.RemoveAt(2);
				Apply(Changed);
				const Editor::Viewer::FEntityMetaDataEvent& Updated = *Log.GetEvents().Last();
				TestTrue(TEXT("Counts in the summary"), Updated.Summary.StartsWith(TEXT("0 added, 1 updated, 0 reparented, 1 removed")));
				TestTrue(TEXT("A's changed field"), HasLine(Updated, APath, TEXT("EntityMetaDataViewerTestValue.LocalTransform: ")));
				TestTrue(TEXT("The new value"), HasLine(Updated, APath, TEXT("X=4.0")));
				TestTrue(TEXT("B's removal, from its copy"), HasLine(Updated, BPath, TEXT("Removed")));

				// Without the world package, X loses its parent
				FEntityMetaDataChanges Changes;
				Store.RemovePackage(FName(WorldPackage), &Changes);
				Log.HandleStoreChanged(Store, Changes);
				const Editor::Viewer::FEntityMetaDataEvent& Removed = *Log.GetEvents().Last();
				TestTrue(TEXT("X becomes a root"), HasLine(Removed, XPath, FString::Printf(TEXT("%s -> <root>"), APath)));
				TestTrue(TEXT("The reparented entity's package in the summary"), Removed.Summary.Contains(ExternalPackage));
				TestTrue(TEXT("A's removal keeps its class"), HasLine(Removed, APath, TEXT("Prefab_C")));
				TestTrue(TEXT("A's removal keeps its parent"), HasLine(Removed, APath, FString::Printf(TEXT("parent %s"), LevelPath)));
				TestTrue(TEXT("A's removal keeps its metadata"), HasLine(Removed, APath, TEXT("EntityMetaDataViewerTestValue: ")));
			});

			It("ShowsReplacedObjectReferencesBeforeAndAfter", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FPackageContents World = MakeWorld();
				World.Entities[1].Metadata[0].Value.GetMutable<FEntityMetaDataViewerTestValue>().Origin = Cube;
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				Editor::Viewer::FEntityMetaDataEventLog Log;
				Store.OnChanging().AddRaw(&Log, &Editor::Viewer::FEntityMetaDataEventLog::HandleStoreChanging);

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Cube, Sphere);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				Log.HandleStoreChanged(Store, Changes);

				if (TestEqual(TEXT("One event"), Log.GetEvents().Num(), 1))
				{
					TestTrue(TEXT("The reference before and after"), HasLine(*Log.GetEvents()[0], APath, TEXT("Cube.Cube")));
					TestTrue(TEXT("The replacement"), HasLine(*Log.GetEvents()[0], APath, TEXT("Sphere.Sphere")));
				}
			});

			It("KeepsTheNewestEvents", [this]()
			{
				Editor::Viewer::FEntityMetaDataEventLog Log;
				for (int32 Index = 0; Index < Editor::Viewer::FEntityMetaDataEventLog::MaxEvents + 5; ++Index)
				{
					Editor::Viewer::FEntityMetaDataEvent Event;
					Event.Summary = FString::FromInt(Index);
					Log.Add(MoveTemp(Event));
				}
				TestEqual(TEXT("Capped"), Log.GetEvents().Num(), Editor::Viewer::FEntityMetaDataEventLog::MaxEvents);
				TestEqual(TEXT("The oldest were dropped"), Log.GetEvents()[0]->Summary, FString(TEXT("5")));

				Log.Clear();
				TestEqual(TEXT("Cleared"), Log.GetEvents().Num(), 0);
			});
		});

		Describe("FViewerDisplays", [this]()
		{
			It("DescribesTheSavedRecordWithoutItsBytes", [this]()
			{
				FPackageContents World = MakeWorld();
				FEntityMetaDataSavedRecord Record;
				Record.ClassPath = FTopLevelAssetPath(PrefabClass);
				Record.bCreatedAtThisLevel = true;
				Record.Decoded.RemovedEntities.Add(TEXT("Trailer"));
				World.Entities[1].Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Record);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);

				const FEntityMetaDataId Id = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataSavedRecord* Saved = Id.IsSet() ? Store.FindMetadata<FEntityMetaDataSavedRecord>(Id) : nullptr;
				if (!TestNotNull(TEXT("A's saved record"), Saved))
				{
					return;
				}
				TArray<Editor::Viewer::FDisplayLine> Lines;
				const Editor::Viewer::FDisplayContext Context
				{
					.Store = Store,
					.Struct = *FEntityMetaDataSavedRecord::StaticStruct(),
					.Memory = Saved,
				};
				if (!TestTrue(TEXT("The saved record has a display"), Editor::Viewer::FViewerDisplays::Get().Describe(Context, Lines)))
				{
					return;
				}
				const Editor::Viewer::FDisplayLine* Class = FindDisplayLine(Lines, TEXT("Class"));
				TestTrue(TEXT("The class by its asset name"), Class != nullptr && Class->Value == TEXT("Prefab_C"));
				const Editor::Viewer::FDisplayLine* Added = FindDisplayLine(Lines, TEXT("Created at this level"));
				TestTrue(TEXT("Created at this level"), Added != nullptr && Added->Value == TEXT("Yes"));
				const Editor::Viewer::FDisplayLine* Removed = FindDisplayLine(Lines, TEXT("Removed entities"));
				TestTrue(TEXT("The removed child entities"), Removed != nullptr && Removed->Value == TEXT("Trailer"));
				const Editor::Viewer::FDisplayLine* Delta = FindDisplayLine(Lines, TEXT("Components delta"));
				TestTrue(TEXT("The delta by its size, not its bytes"), Delta != nullptr && Delta->Value.StartsWith(TEXT("0 bytes")));
				TestFalse(TEXT("No byte array anywhere"), Lines.ContainsByPredicate([](const Editor::Viewer::FDisplayLine& Line)
				{
					return Line.Value.Contains(TEXT("Bytes="));
				}));

				// Not composed: the composed value does not exist yet
				const TConstArrayView<FMetadataRef> Refs = Store.GetMetadataRefs(Id);
				const FMetadataRef* RecordRef = Refs.FindByPredicate([&Store](const FMetadataRef& Ref)
				{
					return Store.GetMetadataStruct(Ref) == FEntityMetaDataSavedRecord::StaticStruct();
				});
				if (TestNotNull(TEXT("The record's ref"), RecordRef))
				{
					TestTrue(TEXT("The composed value is an FEntityMetaDataComposedRecord"), Store.GetComposedMetaDataStruct(*RecordRef) == FEntityMetaDataComposedRecord::StaticStruct());
					TestNull(TEXT("None before the store's first compose"), Store.GetComposedMetaData(*RecordRef));
				}
			});

			It("DescribesComposedComponentsByField", [this]()
			{
				FEntityMetaDataComposedRecord Composed;
				Composed.RemovedComponents.Add(TEXT("Headlight"));
				FEntityMetaDataComposedComponent& Body = Composed.Components.Add(TEXT("Body"));
				Body.ClassPath = FTopLevelAssetPath(TEXT("/Temp/Shapes.Cube_mesh"));
				FEntityMetaDataViewerTestValue Values;
				Values.LocalTransform = FTransform(FVector(7.0, 8.0, 9.0));
				Body.Payload = FInstancedStruct::Make(Values);
				Body.StaleFields.Add(FEntityMetaDataRecordPath::Parse(TEXT("LocalTransform")));

				FEntityMetaDataStore Store;
				TArray<Editor::Viewer::FDisplayLine> Lines;
				const Editor::Viewer::FDisplayContext Context
				{
					.Store = Store,
					.Struct = *FEntityMetaDataComposedRecord::StaticStruct(),
					.Memory = &Composed,
				};
				if (!TestTrue(TEXT("The composed record has a display"), Editor::Viewer::FViewerDisplays::Get().Describe(Context, Lines)))
				{
					return;
				}
				const Editor::Viewer::FDisplayLine* Removed = FindDisplayLine(Lines, TEXT("Removed components"));
				TestTrue(TEXT("The removed components"), Removed != nullptr && Removed->Value == TEXT("Headlight"));
				const Editor::Viewer::FDisplayLine* Component = FindDisplayLine(Lines, TEXT("Body"));
				if (!TestNotNull(TEXT("A line per component"), Component))
				{
					return;
				}
				TestEqual(TEXT("The component's class by its asset name"), Component->Value, FString(TEXT("Cube_mesh")));
				const Editor::Viewer::FDisplayLine* Field = FindDisplayLine(Lines, TEXT("LocalTransform"));
				if (TestNotNull(TEXT("A line per payload field"), Field))
				{
					TestEqual(TEXT("Under its component"), Field->Depth, Component->Depth + 1);
					TestTrue(TEXT("Its value as text"), Field->Value.Contains(TEXT("X=7.0")));
				}
				const Editor::Viewer::FDisplayLine* Stale = FindDisplayLine(Lines, TEXT("Stale fields"));
				TestTrue(TEXT("The values that may differ from loading"), Stale != nullptr && Stale->Value == TEXT("LocalTransform"));
			});

			It("ShowsOtherStructsThroughTheirRegisteredDisplay", [this]()
			{
				Editor::Viewer::FViewerDisplays& Displays = Editor::Viewer::FViewerDisplays::Get();
				const UScriptStruct* Struct = FEntityMetaDataViewerTestValue::StaticStruct();
				TestNull(TEXT("No display by default: a details view"), Displays.Find(Struct));

				Displays.Register(Struct, [](const Editor::Viewer::FDisplayContext& Context, TArray<Editor::Viewer::FDisplayLine>& OutLines)
				{
					OutLines.Add(
					{
						.Label = TEXT("Translation"),
						.Value = static_cast<const FEntityMetaDataViewerTestValue*>(Context.Memory)->LocalTransform.GetTranslation().ToString(),
					});
				});
				ON_SCOPE_EXIT
				{
					Displays.Unregister(Struct);
				};

				FEntityMetaDataViewerTestValue Values;
				Values.LocalTransform = FTransform(FVector(1.0, 2.0, 3.0));
				FEntityMetaDataStore Store;
				TArray<Editor::Viewer::FDisplayLine> Lines;
				TestTrue(TEXT("Described"), Displays.Describe({ .Store = Store, .Struct = *Struct, .Memory = &Values }, Lines));
				TestTrue(TEXT("By the registered display"), Lines.Num() == 1 && Lines[0].Value.Contains(TEXT("X=1.000")));
			});

			It("ShowsAComponentRenamedByComposeUnderItsComposedName", [this]()
			{
				// Truck_1's level saved its component Body as modified; compose renamed Body to Body_0 (a class conflict), so the entity's composed
				// record and the level's report key the component Body_0, the level's report keeping Body as the name the level saved it under
				Read::FEntityInheritanceLevelsReport Records;
				Records.EntityPath = FSoftObjectPath(TEXT("/Temp/M.M:PersistentLevel.Truck_1"));
				Records.Composed.Emplace();
				Records.EntityReadResult.Status = Read::EReadStatus::Valid;
				Records.Composed->Components.Add(TEXT("Body_0"), MakeBody(17, false));
				Records.ComponentReadResults.Add(TEXT("Body_0")).Status = Read::EReadStatus::Valid;
				Read::FEntityInheritanceLevelsReport::FLevel& Instance = Records.Levels.AddDefaulted_GetRef();
				Instance.Kind = Read::EInheritanceLevelKind::Instance;
				Instance.DisplayName = TEXT("Truck_1");
				Instance.ObjectPath = Records.EntityPath;
				Instance.PackageName = TEXT("/Temp/M");
				Instance.bComponentOperationsRead = true;
				Instance.Composed = *Records.Composed;
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& Body = Instance.Components.Add(TEXT("Body_0"));
				Body.SavedName = TEXT("Body");
				Body.Operation = EOverriddenPropertyOperation::Modified;
				Body.SetPaths.Add(MakeWritten(TEXT("TranslucencySortPriority")));

				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Row = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body_0"));
				if (!TestNotNull(TEXT("The component's row, under the name compose gave it"), Row))
				{
					return;
				}
				TestNull(TEXT("No row under the saved name"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body")));
				if (!TestTrue(TEXT("The component's row has a cell for the level"), Row->Cells.Num() > 1))
				{
					return;
				}
				TestTrue(TEXT("The level's operation on the component"), Row->Cells[1].State == Editor::Viewer::EGridCellState::Written && Row->Cells[1].Value == TEXT("modified"));
				TestTrue(TEXT("The level's cell names the saved name"), Row->Cells[1].Tooltip.ToString().Contains(TEXT("Saved as 'Body'")));
			});

			It("WritesVerseFieldNamesAtAnyDepth", [this]()
			{
				// A Verse struct (its field named after a Verse property), held by a plain struct directly and in an array
				const UScriptStruct* VerseStruct = Generated::MakeGeneratedStruct(TEXT("EntityMetaDataViewerTest_VerseStruct"), [](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
				{
					OutFields.Add(new FDoubleProperty(&InOwner, TEXT("__verse_0x12345678_Speed")));
				}, GetTransientPackage());
				const UScriptStruct* Holder = Generated::MakeGeneratedStruct(TEXT("EntityMetaDataViewerTest_Holder"), [VerseStruct](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
				{
					FStructProperty* Single = new FStructProperty(&InOwner, TEXT("Single"));
					Single->Struct = const_cast<UScriptStruct*>(VerseStruct);
					OutFields.Add(Single);
					FArrayProperty* List = new FArrayProperty(&InOwner, TEXT("List"));
					FStructProperty* Element = new FStructProperty(List, TEXT("List"));
					Element->Struct = const_cast<UScriptStruct*>(VerseStruct);
					List->AddCppProperty(Element);
					OutFields.Add(List);
				}, GetTransientPackage());
				const UScriptStruct* Outer = Generated::MakeGeneratedStruct(TEXT("EntityMetaDataViewerTest_Outer"), [Holder](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
				{
					FStructProperty* Field = new FStructProperty(&InOwner, TEXT("Value"));
					Field->Struct = const_cast<UScriptStruct*>(Holder);
					OutFields.Add(Field);
				}, GetTransientPackage());
				const FStructProperty* ValueField = CastField<FStructProperty>(Outer->FindPropertyByName(TEXT("Value")));
				const FProperty* SingleField = Holder->FindPropertyByName(TEXT("Single"));
				const FArrayProperty* ListField = CastField<FArrayProperty>(Holder->FindPropertyByName(TEXT("List")));
				const FDoubleProperty* SpeedField = CastField<FDoubleProperty>(VerseStruct->FindPropertyByName(TEXT("__verse_0x12345678_Speed")));
				if (ValueField == nullptr || SingleField == nullptr || ListField == nullptr || SpeedField == nullptr)
				{
					AddError(TEXT("The test structs are not all found"));
					return;
				}

				FInstancedStruct Value;
				Value.InitializeAs(Holder);
				SpeedField->SetPropertyValue_InContainer(SingleField->ContainerPtrToValuePtr<void>(Value.GetMutableMemory()), 2.0);
				FScriptArrayHelper List(ListField, ListField->ContainerPtrToValuePtr<void>(Value.GetMutableMemory()));
				SpeedField->SetPropertyValue_InContainer(List.GetRawPtr(List.AddValue()), 3.0);

				const FString Text = Editor::Viewer::ExportDisplayValue(*ValueField, Value.GetMemory());
				TestFalse(TEXT("No mangled name"), Text.Contains(TEXT("__verse_0x")));
				TestTrue(TEXT("The nested Verse struct by its field's Verse name"), Text.Contains(TEXT("Single=(Speed=2")));
				TestTrue(TEXT("The array of Verse structs, each by its fields' Verse names"), Text.Contains(TEXT("List=((Speed=3")));
			});

			It("DelimitsTheStringMembersOfAStruct", [this]()
			{
				// A Verse struct with two string fields: Name holds "a,b" in one value; Name "a" and Other "b" in another. Each member is written
				// quoted (PPF_Delimited), as the engine writes struct members, so the two values do not print alike
				const UScriptStruct* VerseStruct = Generated::MakeGeneratedStruct(TEXT("EntityMetaDataViewerTest_StringMembers"), [](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
				{
					OutFields.Add(new FStrProperty(&InOwner, TEXT("__verse_0x12345678_Name")));
					OutFields.Add(new FStrProperty(&InOwner, TEXT("__verse_0x9ABCDEF0_Other")));
				}, GetTransientPackage());
				const UScriptStruct* Outer = Generated::MakeGeneratedStruct(TEXT("EntityMetaDataViewerTest_StringMembersOuter"), [VerseStruct](UScriptStruct& InOwner, TArray<FProperty*>& OutFields)
				{
					FStructProperty* Field = new FStructProperty(&InOwner, TEXT("Value"));
					Field->Struct = const_cast<UScriptStruct*>(VerseStruct);
					OutFields.Add(Field);
				}, GetTransientPackage());
				const FStructProperty* ValueField = CastField<FStructProperty>(Outer->FindPropertyByName(TEXT("Value")));
				const FStrProperty* NameField = CastField<FStrProperty>(VerseStruct->FindPropertyByName(TEXT("__verse_0x12345678_Name")));
				const FStrProperty* OtherField = CastField<FStrProperty>(VerseStruct->FindPropertyByName(TEXT("__verse_0x9ABCDEF0_Other")));
				if (ValueField == nullptr || NameField == nullptr || OtherField == nullptr)
				{
					AddError(TEXT("The test structs are not all found"));
					return;
				}

				FInstancedStruct OneMember;
				OneMember.InitializeAs(VerseStruct);
				NameField->SetPropertyValue_InContainer(OneMember.GetMutableMemory(), TEXT("a,b"));
				FInstancedStruct TwoMembers;
				TwoMembers.InitializeAs(VerseStruct);
				NameField->SetPropertyValue_InContainer(TwoMembers.GetMutableMemory(), TEXT("a"));
				OtherField->SetPropertyValue_InContainer(TwoMembers.GetMutableMemory(), TEXT("b"));

				const FString OneText = Editor::Viewer::ExportDisplayValue(*ValueField, OneMember.GetMemory());
				const FString TwoText = Editor::Viewer::ExportDisplayValue(*ValueField, TwoMembers.GetMemory());
				TestTrue(*FString::Printf(TEXT("The string member holding a comma, quoted: %s"), *OneText), OneText.Contains(TEXT("Name=\"a,b\"")));
				TestTrue(*FString::Printf(TEXT("Each string member quoted: %s"), *TwoText), TwoText.Contains(TEXT("Name=\"a\"")) && TwoText.Contains(TEXT("Other=\"b\"")));
				TestNotEqual(TEXT("The two values do not print alike"), OneText, TwoText);
			});
		});

		Describe("FGridModel", [this]()
		{
			It("NamesColumnsAfterTheLevelsNearestFirst", [this]()
			{
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeTruckRecords(), Editor::Viewer::FGridOptions());
				const TArray<Editor::Viewer::FGridColumn>& Columns = Grid.GetColumns();
				if (!TestEqual(TEXT("Composed, then one column per level, then Class defaults"), Columns.Num(), 5))
				{
					return;
				}
				TestTrue(TEXT("Composed first"), Columns[0].Id == FName(TEXT("Composed")) && Columns[0].Label.ToString() == TEXT("Composed") && Columns[0].Kind == Editor::Viewer::EGridColumnKind::Composed);
				TestTrue(TEXT("The Composed column's tooltip"), Columns[0].Tooltip.ToString().StartsWith(TEXT("What loading builds: every level folded")));
				TestTrue(TEXT("Result view: a level's tooltip says what its cells show"), Columns[1].Tooltip.ToString().Contains(TEXT("Value at Truck_1's level, every farther level applied")));
				TestEqual(TEXT("The instance level, by the entity's name"), Columns[1].Label.ToString(), FString(TEXT("Truck_1")));
				TestEqual(TEXT("The nearest prefab, by its asset name"), Columns[2].Label.ToString(), FString(TEXT("P_TruckLite")));
				TestTrue(TEXT("The farthest prefab"), Columns[3].Label.ToString() == TEXT("P_Truck") && Columns[3].Kind == Editor::Viewer::EGridColumnKind::Level && Columns[3].LevelIndex == 2);
				TestTrue(TEXT("Class defaults last"), Columns[4].Id == FName(TEXT("ClassDefaults")) && Columns[4].Kind == Editor::Viewer::EGridColumnKind::ClassDefaults && Columns[4].LevelIndex == INDEX_NONE);
				TestTrue(TEXT("A level column keeps the name it shows, for its unique suffix; the others none"), Columns[1].ObjectName == FName(TEXT("Truck_1")) && Columns[0].ObjectName.IsNone() && Columns[4].ObjectName.IsNone());
				TestTrue(TEXT("The level's tooltip names its object and package"), Columns[2].Tooltip.ToString().Contains(TEXT("/Temp/P_TruckLite.Default__P_TruckLite_C")) && Columns[2].Tooltip.ToString().Contains(TEXT("\n/Temp/P_TruckLite")));
				TestTrue(TEXT("The entity row comes first"), !Grid.GetRootRows().IsEmpty() && Grid.GetRootRows()[0]->Kind == Editor::Viewer::EGridRowKind::Entity);
			});

			It("GivesEachLevelAColor", [this]()
			{
				TestTrue(TEXT("The nearest level: blue #5B9BD5"), Editor::Viewer::GetLevelColor(0).Equals(FLinearColor(FColor(0x5B, 0x9B, 0xD5))));
				TestTrue(TEXT("The second: amber #D9A65A"), Editor::Viewer::GetLevelColor(1).Equals(FLinearColor(FColor(0xD9, 0xA6, 0x5A))));
				TestTrue(TEXT("The sixth: red #D9787A"), Editor::Viewer::GetLevelColor(5).Equals(FLinearColor(FColor(0xD9, 0x78, 0x7A))));
				TestTrue(TEXT("The palette repeats past six levels"), Editor::Viewer::GetLevelColor(6).Equals(Editor::Viewer::GetLevelColor(0)) && Editor::Viewer::GetLevelColor(7).Equals(Editor::Viewer::GetLevelColor(1)));
				bool bDistinct = true;
				for (int32 A = 0; A < 6; ++A)
				{
					for (int32 B = A + 1; B < 6; ++B)
					{
						bDistinct &= !Editor::Viewer::GetLevelColor(A).Equals(Editor::Viewer::GetLevelColor(B));
					}
					bDistinct &= !Editor::Viewer::GetLevelColor(A).Equals(Editor::Viewer::GetClassDefaultsColor());
				}
				TestTrue(TEXT("Six distinct colors, none the class defaults' grey"), bDistinct);
			});

			It("MarksWhatEachLevelSavedInTheSavedRecordsView", [this]()
			{
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeTruckRecords(), MakeSavedRecordsOptions());
				const TArray<Editor::Viewer::FGridColumn>& Columns = Grid.GetColumns();
				if (!TestEqual(TEXT("The level columns only: no Composed, no Class defaults"), Columns.Num(), 3))
				{
					return;
				}
				TestTrue(TEXT("Truck_1, then P_TruckLite, then P_Truck"), Columns[0].Id == FName(TEXT("Level0")) && Columns[1].Id == FName(TEXT("Level1")) && Columns[2].Id == FName(TEXT("Level2")));
				TestTrue(TEXT("A level's tooltip says what its cells show"), Columns[0].Tooltip.ToString().Contains(TEXT("Saved by Truck_1's record: nothing inherited, nothing composed")));
				TestEqual(TEXT("FindColumn gives a cell's index"), Grid.FindColumn(TEXT("Level1")), 1);
				TestEqual(TEXT("No Composed column in this view"), Grid.FindColumn(TEXT("Composed")), int32(INDEX_NONE));
				const Editor::Viewer::FGridRow* Priority = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("TranslucencySortPriority"));
				if (!TestNotNull(TEXT("A row for the sort priority, which two levels saved"), Priority) || !TestEqual(TEXT("A cell per column"), Priority->Cells.Num(), 3))
				{
					return;
				}
				TestTrue(TEXT("Truck_1: written, 17"), Priority->Cells[0].Value == TEXT("17") && Priority->Cells[0].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("Truck_1: the cell names the record that saved it"), Priority->Cells[0].Tooltip.ToString().StartsWith(TEXT("Saved by Truck_1's record")));
				TestTrue(TEXT("P_TruckLite: written, 13"), Priority->Cells[1].Value == TEXT("13") && Priority->Cells[1].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("P_Truck, whose operations could not be read: undetermined, blank"), Priority->Cells[2].Value.IsEmpty() && Priority->Cells[2].State == Editor::Viewer::EGridCellState::Undetermined);
				TestTrue(TEXT("No bar: there is no composed value in this view"), Priority->Cells[0].Bar == Editor::Viewer::EGridCellBar::None && Priority->Cells[1].Bar == Editor::Viewer::EGridCellBar::None);

				const Editor::Viewer::FGridRow* CastShadow = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("CastShadow"));
				if (TestNotNull(TEXT("A row for cast shadow"), CastShadow))
				{
					TestTrue(TEXT("P_TruckLite: stale, an alert"), CastShadow->Cells[1].State == Editor::Viewer::EGridCellState::Alert);
					TestTrue(TEXT("Truck_1: saved nothing, blank"), CastShadow->Cells[0].State == Editor::Viewer::EGridCellState::NotTouched && CastShadow->Cells[0].Value.IsEmpty());
				}
				TestNull(TEXT("No row for a field no level saved"), UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("HiddenInGame")));
				bool bAnyMetaData = false;
				Grid.ForEachRow([&bAnyMetaData](const Editor::Viewer::FGridRow& Row, int32 Depth) { bAnyMetaData |= Row.Kind == Editor::Viewer::EGridRowKind::MetaDataStruct || Row.Kind == Editor::Viewer::EGridRowKind::MetaDataField; });
				TestFalse(TEXT("No decoded metadata struct in this view"), bAnyMetaData);
				const Editor::Viewer::FGridRow* Siren = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Siren"));
				TestTrue(TEXT("Siren, added by P_TruckLite without values: its row, with nothing under it"), Siren != nullptr && Siren->Children.IsEmpty() && Siren->Cells[1].State == Editor::Viewer::EGridCellState::Added);
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				if (TestNotNull(TEXT("Headlight, which only Truck_1's removal saved: its row"), Headlight))
				{
					TestTrue(TEXT("Headlight: greyed, a removed component"), Headlight->bGreyed);
					TestTrue(TEXT("Headlight: removed at Truck_1"), Headlight->Cells[0].State == Editor::Viewer::EGridCellState::Removed && Headlight->Cells[0].Value == TEXT("removed"));
					TestTrue(TEXT("Headlight: P_TruckLite saved nothing about it, blank"), Headlight->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched && Headlight->Cells[1].Value.IsEmpty());
					TestTrue(TEXT("Headlight: P_Truck's operations could not be read, not read"), Headlight->Cells[2].State == Editor::Viewer::EGridCellState::Undetermined && Headlight->Cells[2].Value == TEXT("not read"));
				}
			});

			It("ShowsOnlyWhatEachLevelSavedWholeInTheSavedRecordsView", [this]()
			{
				// Truck_1 also changes Body's CastShadow element by element (as a container: Modified), and P_Truck's composed CastShadow is
				// stale although P_Truck wrote no CastShadow
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(
				{
					.Path = FEntityMetaDataRecordPath::Parse(TEXT("CastShadow")),
					.Operation = EOverriddenPropertyOperation::Modified,
				});
				Records.Levels[2].Composed->Components[TEXT("Body")].StaleFields.Add(FEntityMetaDataRecordPath::Parse(TEXT("CastShadow")));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* CastShadow = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("CastShadow"));
				const Editor::Viewer::FGridRow* Priority = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("TranslucencySortPriority"));
				if (!TestNotNull(TEXT("A row for cast shadow"), CastShadow) || !TestNotNull(TEXT("A row for the sort priority"), Priority))
				{
					return;
				}
				TestTrue(TEXT("Truck_1, element by element: written, no value (the composed value also holds farther levels' elements)"), CastShadow->Cells[0].State == Editor::Viewer::EGridCellState::Written && CastShadow->Cells[0].Value.IsEmpty());
				TestTrue(TEXT("Truck_1, element by element: the tooltip says why no value is shown"), CastShadow->Cells[0].Tooltip.ToString().Contains(TEXT("element by element")));
				TestTrue(TEXT("Truck_1, a value replaced whole: its value"), Priority->Cells[0].State == Editor::Viewer::EGridCellState::Written && Priority->Cells[0].Value == TEXT("17"));
				TestTrue(TEXT("P_TruckLite wrote CastShadow, stale: an alert"), CastShadow->Cells[1].State == Editor::Viewer::EGridCellState::Alert);
				TestTrue(TEXT("P_Truck, whose operations could not be read: undetermined, no alert, blank, although its composed value is stale"), CastShadow->Cells[2].State == Editor::Viewer::EGridCellState::Undetermined && CastShadow->Cells[2].Value.IsEmpty());
			});

			It("ListsTheSavedValuesByVerseNames", [this]()
			{
				// Truck_1 also saves a value of Body whose payload field name (__verse_0x12345678_Glow, mangled) differs from its Verse name (Glow),
				// and a value inside a mangled struct field: Speed holds Value, both mangled
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(
				{
					.Path = FEntityMetaDataRecordPath::Parse(TEXT("__verse_0x12345678_Glow")),
				});
				const FEntityMetaDataRecordPath NestedPath = FEntityMetaDataRecordPath::Parse(TEXT("__verse_0x12345678_Speed.__verse_0x9ABCDEF0_Value"));
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(
				{
					.Path = NestedPath,
				});
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				TestTrue(TEXT("The Result view by default"), Editor::Viewer::FGridOptions().View == Editor::Viewer::EGridView::Result);
				bool bAnySaved = false;
				Grid.ForEachRow([&bAnySaved](const Editor::Viewer::FGridRow& Row, int32 Depth) { bAnySaved |= Row.Kind == Editor::Viewer::EGridRowKind::Property; });
				TestFalse(TEXT("Result view: no saved value rows"), bAnySaved);
				TestNotNull(TEXT("Result view: the component rows"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body")));

				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Glow = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Glow"));
				TestTrue(TEXT("Saved records: the value labelled with its Verse name, its payload field name kept"), Glow != nullptr && Glow->Label.ToString() == TEXT("Glow") && Glow->Path.ToString() == TEXT("__verse_0x12345678_Glow"));
				TestTrue(TEXT("Saved records: the payload field name in the tooltip"), Glow != nullptr && Glow->Tooltip.ToString().Contains(TEXT("Payload field __verse_0x12345678_Glow")));
				const Editor::Viewer::FGridRow* Speed = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Speed"));
				const Editor::Viewer::FGridRow* Value = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Speed.Value"));
				TestTrue(TEXT("Saved records: every part of a nested path by its Verse name"), Speed != nullptr && Value != nullptr && Speed->Label.ToString() == TEXT("Speed") && Value->Label.ToString() == TEXT("Value") && Speed->Children.Num() == 1 && Speed->Children[0].Get() == Value);
				TestTrue(TEXT("Saved records: the mangled path in the tooltip"), Value != nullptr && Value->Tooltip.ToString().Contains(NestedPath.ToString()));
				const Editor::Viewer::FGridRow* Body = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body"));
				TestTrue(TEXT("Saved records: the values straight under the component row"), Body != nullptr && Body->Children.ContainsByPredicate([](const TSharedPtr<Editor::Viewer::FGridRow>& Row) { return Row->Kind == Editor::Viewer::EGridRowKind::Property; }));

				Editor::Viewer::FGridOptions Options = MakeSavedRecordsOptions();
				Options.bShowInheritedFields = true;
				Grid.Build(Records, Options);
				TestNull(TEXT("Show inherited fields does not add unsaved values"), UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("HiddenInGame")));
			});

			It("KeepsOnlyTheEntityLevelOnRequest", [this]()
			{
				Editor::Viewer::FGridOptions Options = MakeSavedRecordsOptions();
				Options.bOnlyEntityLevel = true;
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeTruckRecords(), Options);
				if (!TestEqual(TEXT("One column: the entity's own level"), Grid.GetColumns().Num(), 1))
				{
					return;
				}
				TestTrue(TEXT("Truck_1's column"), Grid.GetColumns()[0].Id == FName(TEXT("Level0")));
				const Editor::Viewer::FGridRow* Priority = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("TranslucencySortPriority"));
				TestTrue(TEXT("The sort priority Truck_1 saved, one cell"), Priority != nullptr && Priority->Cells.Num() == 1 && Priority->Cells[0].Value == TEXT("17"));
				TestNull(TEXT("Cast shadow: only P_TruckLite saved it"), UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("CastShadow")));
				TestNull(TEXT("Siren: only P_TruckLite saved it"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Siren")));
				TestNotNull(TEXT("Horn: Truck_1 replaced its class"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Horn")));
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				TestTrue(TEXT("Headlight: Truck_1 removed it, one cell"), Headlight != nullptr && Headlight->Cells.Num() == 1 && Headlight->Cells[0].State == Editor::Viewer::EGridCellState::Removed);
			});

			It("KeepsTheComponentsALevelMayHaveSavedWhenItsOperationsWereNotRead", [this]()
			{
				// Truck_1's record is kept, but its component operations are not read (as for a level whose base cannot be read): the
				// fold reports no component entry and no removal for the level
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].bComponentOperationsRead = false;
				Records.Levels[0].Components.Reset();
				Records.Levels[0].ComponentRemovals.Reset();
				Editor::Viewer::FGridOptions Options = MakeSavedRecordsOptions();
				Options.bOnlyEntityLevel = true;
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Options);
				TestNotNull(TEXT("Body: Truck_1 may have saved it"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body")));
				TestNotNull(TEXT("Siren: Truck_1 may have saved it"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Siren")));
				TestNull(TEXT("Headlight: not in the composed record"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight")));

				// The Result view, Show inherited fields off: when no level's operations were read, no level is known to set a metadata field,
				// but any level may have: the field rows stay, undetermined, rather than the struct reading as at its class defaults
				const FMetaDataUseScope UseScope;
				Read::FEntityInheritanceLevelsReport TransformRecords;
				FString WrittenPath;
				if (!TestTrue(TEXT("Transform records made from the transform component's class defaults"), MakeTransformRecords(TransformRecords, WrittenPath)))
				{
					return;
				}
				for (Read::FEntityInheritanceLevelsReport::FLevel& Level : TransformRecords.Levels)
				{
					Level.bComponentOperationsRead = false;
					Level.Components.Reset();
				}
				const FString TransformStruct = FEntityMetaDataTransformComponentValues::StaticStruct()->GetStructCPPName();
				const FString TranslationName = GET_MEMBER_NAME_STRING_CHECKED(FEntityMetaDataTransformComponentValues, LocalTransform) + FString(TEXT(".Translation"));
				Editor::Viewer::FGridModel ResultGrid;
				ResultGrid.Build(TransformRecords, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Translation = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(ResultGrid, TransformName, TransformStruct, TranslationName);
				if (TestNotNull(TEXT("Result view, no level's operations read: the translation's metadata field row stays"), Translation))
				{
					TestTrue(TEXT("Truck_1 and P_Truck: undetermined"), Translation->Cells[1].State == Editor::Viewer::EGridCellState::Undetermined && Translation->Cells[2].State == Editor::Viewer::EGridCellState::Undetermined);
					TestFalse(TEXT("Not marked inherited only: a level may set it"), Translation->bInheritedOnly);
					TestTrue(TEXT("Composed: undetermined, not claimed as the class default"), Translation->Cells[0].State == Editor::Viewer::EGridCellState::Undetermined && Translation->Cells[0].Bar != Editor::Viewer::EGridCellBar::ClassDefaults && !Translation->Cells[0].bFromClassDefaults);
					TestFalse(TEXT("Composed: the tooltip does not say no level writes it"), Translation->Cells[0].Tooltip.ToString().Contains(TEXT("No level writes a value it is read from")));
				}
			});

			It("ShowsComponentChangesOnTheComponentRow", [this]()
			{
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeTruckRecords(), Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				const Editor::Viewer::FGridRow* Siren = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Siren"));
				const Editor::Viewer::FGridRow* Horn = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Horn"));
				const Editor::Viewer::FGridRow* Body = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body"));
				if (!TestNotNull(TEXT("A row per component, removed ones included: Headlight"), Headlight) || !TestNotNull(TEXT("A row per component, removed ones included: Siren"), Siren) || !TestNotNull(TEXT("A row per component, removed ones included: Horn"), Horn) || !TestNotNull(TEXT("A row per component, removed ones included: Body"), Body))
				{
					return;
				}
				TestFalse(TEXT("No separate note row for a component operation"), HasChildLabel(*Siren, TEXT("Siren: added")) || HasChildLabel(*Headlight, TEXT("Headlight: removed")) || HasChildLabel(*Horn, TEXT("Horn: class replaced")));
				TestTrue(TEXT("Siren: the added icon in the column of the level that added it"), Siren->Cells[2].State == Editor::Viewer::EGridCellState::Added && Siren->Cells[2].Value == TEXT("added") && Siren->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched);
				TestTrue(TEXT("Horn: class replaced at Truck_1, on its component row"), Horn->Cells[1].Value == TEXT("class replaced (HornA -> HornB)") && Horn->Cells[1].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("P_Truck's operations could not be read: undetermined"), Body->Cells[3].State == Editor::Viewer::EGridCellState::Undetermined);
				TestTrue(TEXT("Body: modified at Truck_1"), Body->Cells[1].State == Editor::Viewer::EGridCellState::Written && Body->Cells[1].Value == TEXT("modified"));
				TestTrue(TEXT("Body: the tooltip names the operation first"), Body->Cells[1].Tooltip.ToString().StartsWith(TEXT("Modified at this level")));
				TestTrue(TEXT("Body: its read status"), Body->Cells[0].Value.StartsWith(TEXT("Valid")));
				TestTrue(TEXT("Body: its class's defaults"), Body->Cells[4].Value == TEXT("Cube_mesh") && Body->Cells[4].bGreyed);
				TestTrue(TEXT("Siren: no class defaults"), Siren->Cells[4].Value == TEXT("class not available"));
			});

			It("GreysRemovedComponentsAndHidesThemOnRequest", [this]()
			{
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				// P_TruckLite saved a value of Headlight before Truck_1 removed it
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& LiteHeadlight = Records.Levels[1].Components.Add(TEXT("Headlight"));
				LiteHeadlight.Operation = EOverriddenPropertyOperation::Modified;
				LiteHeadlight.SetPaths.Add(MakeWritten(TEXT("CastShadow")));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				if (!TestNotNull(TEXT("Show removed (the default): the removed component is listed"), Headlight))
				{
					return;
				}
				TestTrue(TEXT("Greyed and folded away"), Headlight->bGreyed && Headlight->bCollapsedByDefault);
				const Editor::Viewer::FGridCell& Composed = Headlight->Cells[0];
				TestTrue(TEXT("Composed: removed at Truck_1, in Truck_1's color"), Composed.Value == TEXT("removed at Truck_1") && Composed.State == Editor::Viewer::EGridCellState::Removed && Composed.Bar == Editor::Viewer::EGridCellBar::Level && Composed.SourceLevel == 0);
				TestTrue(TEXT("Composed: names the level Truck_1, for its unique suffix"), Composed.ObjectNames == TArray<FName>({ FName(TEXT("Truck_1")) }));
				TestTrue(TEXT("Truck_1: the removed icon and its bar"), Headlight->Cells[1].State == Editor::Viewer::EGridCellState::Removed && Headlight->Cells[1].Bar == Editor::Viewer::EGridCellBar::Level);
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Saved = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Headlight"), TEXT("CastShadow"));
				TestTrue(TEXT("Saved records: the values a level saved stay, greyed, without bars"), Saved != nullptr && Saved->bGreyed && Saved->Cells[1].bGreyed && Saved->Cells[1].Bar == Editor::Viewer::EGridCellBar::None);
				const Editor::Viewer::FGridRow* SavedHeadlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				TestTrue(TEXT("Saved records: Truck_1 removed it"), SavedHeadlight != nullptr && SavedHeadlight->Cells[0].State == Editor::Viewer::EGridCellState::Removed);

				Editor::Viewer::FGridOptions Options;
				Options.bShowRemoved = false;
				Grid.Build(Records, Options);
				TestNull(TEXT("Show removed off: no row"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight")));
				TestNotNull(TEXT("Show removed off: the other components stay"), UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body")));
			});

			It("LeavesARemovalUndeterminedWhenANearerLevelWasNotRead", [this]()
			{
				// P_TruckLite removes Headlight instead of Truck_1
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].ComponentRemovals.Reset();
				Records.Levels[1].ComponentRemovals.Add(TEXT("Headlight"));
				Records.Levels[1].Composed->Components.Remove(TEXT("Headlight"));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				if (!TestNotNull(TEXT("Every nearer level read: Headlight's row"), Headlight))
				{
					return;
				}
				TestTrue(TEXT("Every nearer level read: removed at P_TruckLite, in P_TruckLite's color"), Headlight->Cells[0].Value == TEXT("removed at P_TruckLite") && Headlight->Cells[0].State == Editor::Viewer::EGridCellState::Removed && Headlight->Cells[0].Bar == Editor::Viewer::EGridCellBar::Level && Headlight->Cells[0].SourceLevel == 1);

				// Truck_1's component operations could not be read: it may have added a component named Headlight again (compose leaves a
				// component of an unread level out of the composed record)
				Records.Levels[0].bComponentOperationsRead = false;
				Records.Levels[0].Components.Reset();
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				if (!TestNotNull(TEXT("A nearer level not read: Headlight's row"), Headlight))
				{
					return;
				}
				const Editor::Viewer::FGridCell& Composed = Headlight->Cells[0];
				TestTrue(TEXT("A nearer level not read: undetermined, the removing level still named"), Composed.Value == TEXT("removed at P_TruckLite") && Composed.State == Editor::Viewer::EGridCellState::Undetermined);
				TestTrue(TEXT("A nearer level not read: no source, no bar"), Composed.SourceLevel == INDEX_NONE && Composed.Bar == Editor::Viewer::EGridCellBar::None && Headlight->Cells[2].Bar == Editor::Viewer::EGridCellBar::None);
				TestTrue(TEXT("A nearer level not read: the tooltip says why"), Composed.Tooltip.ToString().Contains(TEXT("unless a nearer level whose component operations could not be read added it again")));
				TestTrue(TEXT("P_TruckLite: still its removed icon"), Headlight->Cells[2].State == Editor::Viewer::EGridCellState::Removed);

				// P_TruckLite's operations could not be read either: no level read removes it, and an unread level may add it again
				Records.Levels[1].bComponentOperationsRead = false;
				Records.Levels[1].Components.Reset();
				Records.Levels[1].ComponentRemovals.Reset();
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				TestTrue(TEXT("No removing level read: removed, undetermined"), Headlight != nullptr && Headlight->Cells[0].Value == TEXT("removed") && Headlight->Cells[0].State == Editor::Viewer::EGridCellState::Undetermined);
			});

			It("ShowsASetWholeComponentOnceOnItsRow", [this]()
			{
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].Components[TEXT("Body")].bWholeComponent = true;
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Body = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body"));
				const Editor::Viewer::FGridRow* Priority = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("TranslucencySortPriority"));
				if (!TestNotNull(TEXT("Body"), Body) || !TestNotNull(TEXT("Body's sort priority"), Priority))
				{
					return;
				}
				TestTrue(TEXT("The component row: set whole at Truck_1"), Body->Cells[0].State == Editor::Viewer::EGridCellState::SetWhole && Body->Cells[0].Value == TEXT("set whole"));
				const Editor::Viewer::FGridRow* CastShadow = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("CastShadow"));
				TestTrue(TEXT("A value Truck_1 did not write: Truck_1's, without an icon of its own"), CastShadow != nullptr && CastShadow->Cells[0].State == Editor::Viewer::EGridCellState::InWholeComponent && CastShadow->Cells[0].Value == TEXT("False") && Editor::Viewer::SEntityMetaDataGrid::GetCellBrush(Editor::Viewer::EGridCellState::InWholeComponent) == nullptr);
				TestTrue(TEXT("Its source is Truck_1, without a bar in this view"), CastShadow != nullptr && CastShadow->Cells[0].SourceLevel == 0 && CastShadow->Cells[0].Bar == Editor::Viewer::EGridCellBar::None);
			});

			It("SaysWhereTheEntityComesFrom", [this]()
			{
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Entity = Grid.GetRootRows().IsEmpty() ? nullptr : Grid.GetRootRows()[0].Get();
				if (!TestNotNull(TEXT("The first root row"), Entity) || !TestTrue(TEXT("The entity row"), Entity->Kind == Editor::Viewer::EGridRowKind::Entity))
				{
					return;
				}
				TestTrue(TEXT("Created at Truck_1 (its record says so), an instance of P_TruckLite"), Entity->Children.Num() == 1 && Entity->Children[0]->Kind == Editor::Viewer::EGridRowKind::EntityOrigin && Entity->Children[0]->Label.ToString() == TEXT("created at Truck_1 (instance of P_TruckLite)"));
				TestTrue(TEXT("The origin row names Truck_1 then P_TruckLite, for their unique suffixes"), Entity->Children.Num() == 1 && Entity->Children[0]->ObjectNames == TArray<FName>({ FName(TEXT("Truck_1")), FName(TEXT("P_TruckLite")) }));
				TestTrue(TEXT("Class defaults: the entity's class"), Entity->Cells[4].Value == TEXT("P_TruckLite_C"));

				Records.Levels[0].bCreatedAtThisLevel = false;
				Records.bClassAvailable = false;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				Entity = Grid.GetRootRows()[0].Get();
				TestTrue(TEXT("Not created at its level: inherited from the nearest prefab"), Entity->Children.Num() == 1 && Entity->Children[0]->Label.ToString() == TEXT("inherited from P_TruckLite"));
				TestTrue(TEXT("A class not in memory"), Entity->Cells[4].Value == TEXT("class not available"));
			});

			It("BuildsMetaDataStructsLevelByLevel", [this]()
			{
				const FMetaDataUseScope UseScope;
				Read::FEntityInheritanceLevelsReport Records;
				FString WrittenPath;
				if (!TestTrue(TEXT("Transform records made from the transform component's class defaults"), MakeTransformRecords(Records, WrittenPath)))
				{
					return;
				}
				const FString TransformStruct = FEntityMetaDataTransformComponentValues::StaticStruct()->GetStructCPPName();
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Component = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TransformName);
				if (!TestNotNull(TEXT("The component row"), Component) || !TestTrue(TEXT("The component row has children"), Component->Children.Num() >= 1))
				{
					return;
				}
				TestTrue(TEXT("The decoded metadata struct"), Component->Children[0]->Kind == Editor::Viewer::EGridRowKind::MetaDataStruct && Component->Children[0]->Label.ToString() == TransformStruct);
				TestFalse(TEXT("No saved value rows in the Result view"), Component->Children.ContainsByPredicate([](const TSharedPtr<Editor::Viewer::FGridRow>& Row) { return Row->Kind == Editor::Viewer::EGridRowKind::Property; }));
				TestTrue(TEXT("The base prefab: added, the instance: modified"), Component->Cells[2].State == Editor::Viewer::EGridCellState::Added && Component->Cells[1].State == Editor::Viewer::EGridCellState::Written);

				// A struct field of the metadata struct opens into its own fields
				const FString LocalTransformName = GET_MEMBER_NAME_STRING_CHECKED(FEntityMetaDataTransformComponentValues, LocalTransform);
				const Editor::Viewer::FGridRow* LocalTransform = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, LocalTransformName);
				const Editor::Viewer::FGridRow* Translation = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, LocalTransformName + TEXT(".Translation"));
				if (!TestNotNull(TEXT("LocalTransform"), LocalTransform) || !TestNotNull(TEXT("Translation"), Translation) || !TestTrue(TEXT("LocalTransform, with Translation under it"), LocalTransform->Children.ContainsByPredicate([Translation](const TSharedPtr<Editor::Viewer::FGridRow>& Row) { return Row.Get() == Translation; })))
				{
					return;
				}
				TestTrue(TEXT("LocalTransform: values inside it set at both levels"), LocalTransform->Cells[1].State == Editor::Viewer::EGridCellState::WrittenInside && LocalTransform->Cells[2].State == Editor::Viewer::EGridCellState::WrittenInside);
				TestTrue(TEXT("Composed: 1600, from Truck_1, without an icon"), Translation->Cells[0].Value.Contains(TEXT("1600")) && Translation->Cells[0].SourceLevel == 0 && Translation->Cells[0].Bar == Editor::Viewer::EGridCellBar::Level && Translation->Cells[0].State == Editor::Viewer::EGridCellState::NotTouched);
				TestTrue(TEXT("Truck_1: written, 1600, the bar"), Translation->Cells[1].State == Editor::Viewer::EGridCellState::Written && Translation->Cells[1].Value.Contains(TEXT("1600")) && Translation->Cells[1].Bar == Editor::Viewer::EGridCellBar::Level);
				TestTrue(TEXT("Truck_1: the value at its level, every farther level applied"), Translation->Cells[1].Tooltip.ToString().StartsWith(TEXT("Value at Truck_1's level, every farther level applied")));
				TestTrue(TEXT("P_Truck, the base prefab that added the component: written, 100"), Translation->Cells[2].State == Editor::Viewer::EGridCellState::Written && Translation->Cells[2].Value.Contains(TEXT("100")) && Translation->Cells[2].Bar == Editor::Viewer::EGridCellBar::None);
				TestTrue(TEXT("Class defaults: the class's value, greyed"), Translation->Cells[3].bFromClassDefaults && Translation->Cells[3].bGreyed && !Translation->Cells[3].Value.IsEmpty() && !Translation->Cells[3].Value.Contains(TEXT("100")));
				// Marked per field: both levels changed the transform component, but neither changed its rotation or bOriginSet from the class
				// defaults, so those fields have no row unless inherited fields are shown, and are marked at no level then
				const FString RotationName = LocalTransformName + TEXT(".Rotation");
				const FString OriginSetName = GET_MEMBER_NAME_STRING_CHECKED(FEntityMetaDataTransformComponentValues, bOriginSet);
				TestNull(TEXT("Rotation: at its class default at every level, no row by default"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, RotationName));
				TestNull(TEXT("bOriginSet: at its class default at every level, no row by default"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, OriginSetName));
				Editor::Viewer::FGridOptions Inherited;
				Inherited.bShowInheritedFields = true;
				Grid.Build(Records, Inherited);
				const Editor::Viewer::FGridRow* Rotation = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, RotationName);
				TestTrue(TEXT("Show inherited fields: Rotation, marked at no level, from the class defaults"), Rotation != nullptr && Rotation->bInheritedOnly && Rotation->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched && Rotation->Cells[2].State == Editor::Viewer::EGridCellState::NotTouched && Rotation->Cells[0].Bar == Editor::Viewer::EGridCellBar::ClassDefaults);
				TestNotNull(TEXT("Show inherited fields: bOriginSet"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, OriginSetName));
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Saved = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TransformName, Read::MakeDisplayPath(FEntityMetaDataRecordPath::Parse(WrittenPath)));
				TestTrue(TEXT("Saved records: the translation both levels saved"), Saved != nullptr && Saved->Cells[0].State == Editor::Viewer::EGridCellState::Written && Saved->Cells[1].State == Editor::Viewer::EGridCellState::Written && Saved->Cells[0].SourceLevel == 0);

			});

			It("LeavesTheWriteStatusUndeterminedWhereALevelsOperationsWereNotRead", [this]()
			{
				const FMetaDataUseScope UseScope;
				Read::FEntityInheritanceLevelsReport Records;
				FString WrittenPath;
				if (!TestTrue(TEXT("Transform records made from the transform component's class defaults"), MakeTransformRecords(Records, WrittenPath)))
				{
					return;
				}
				Records.Levels[1].bComponentOperationsRead = false;
				const FString TransformStruct = FEntityMetaDataTransformComponentValues::StaticStruct()->GetStructCPPName();
				const FString TranslationName = GET_MEMBER_NAME_STRING_CHECKED(FEntityMetaDataTransformComponentValues, LocalTransform) + FString(TEXT(".Translation"));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Translation = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TransformName, TransformStruct, TranslationName);
				if (TestNotNull(TEXT("The translation's metadata field row"), Translation))
				{
					TestTrue(TEXT("P_Truck, operations not read: undetermined, not 'not set at this level'"), Translation->Cells[2].State == Editor::Viewer::EGridCellState::Undetermined && !Translation->Cells[2].Tooltip.ToString().Contains(TEXT("not set at this level")));
					TestTrue(TEXT("Truck_1 still wrote it"), Translation->Cells[1].State == Editor::Viewer::EGridCellState::Written);
				}
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Saved = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TransformName, Read::MakeDisplayPath(FEntityMetaDataRecordPath::Parse(WrittenPath)));
				if (TestNotNull(TEXT("The translation's saved value row"), Saved))
				{
					TestTrue(TEXT("P_Truck, operations not read: undetermined, not 'not touched'"), Saved->Cells[1].State == Editor::Viewer::EGridCellState::Undetermined);
					TestTrue(TEXT("Truck_1 still wrote it"), Saved->Cells[0].State == Editor::Viewer::EGridCellState::Written);
				}
			});

			It("WarnsOfAMetaDataFieldStaleAtTheLevelThatWroteIt", [this]()
			{
				const FMetaDataUseScope UseScope;
				UClass* Class = verse::mesh_component::StaticClass();
				const Record::FComponentLevel* Defaults = Record::GetDefaultsLevel(*Class);
				if (!TestNotNull(TEXT("The mesh component class's defaults level"), Defaults) || !TestTrue(TEXT("The mesh component class has recorded values"), Defaults->Header.IsSet() && Defaults->Payload.GetScriptStruct() != nullptr))
				{
					return;
				}
				auto MakeMesh = [Class, Defaults]()
				{
					FEntityMetaDataComposedComponent Component;
					Component.ClassPath = FTopLevelAssetPath(*Class->GetPathName());
					Component.Class = Class;
					Component.Header = Defaults->Header;
					Component.Payload = Defaults->Payload;
					return Component;
				};
				// Truck_1, an instance of a prefab P_Truck, and P_Truck both write Body's CastShadow; P_Truck's payload holds none of the fields
				// the mesh values are read from (as a payload of a type older than the record rules), so CastShadow is stale at P_Truck's level
				// only: the payload of the nearer level Truck_1 holds it
				Read::FEntityInheritanceLevelsReport Records;
				Records.EntityPath = FSoftObjectPath(TEXT("/Temp/M.M:PersistentLevel.Truck_1"));
				Records.Composed.Emplace();
				Records.EntityReadResult.Status = Read::EReadStatus::Valid;
				Records.Composed->Components.Add(TEXT("Body"), MakeMesh());
				Records.ComponentReadResults.Add(TEXT("Body")).Status = Read::EReadStatus::Valid;
				Records.ClassDefaults.Components.Add(TEXT("Body"), MakeMesh());
				Read::FEntityInheritanceLevelsReport::FLevel& Instance = Records.Levels.AddDefaulted_GetRef();
				Instance.Kind = Read::EInheritanceLevelKind::Instance;
				Instance.DisplayName = TEXT("Truck_1");
				Instance.bComponentOperationsRead = true;
				Instance.Composed = *Records.Composed;
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& InstanceBody = Instance.Components.Add(TEXT("Body"));
				InstanceBody.Operation = EOverriddenPropertyOperation::Modified;
				InstanceBody.SetPaths.Add(MakeWritten(TEXT("CastShadow")));
				Read::FEntityInheritanceLevelsReport::FLevel& Prefab = Records.Levels.AddDefaulted_GetRef();
				Prefab.Kind = Read::EInheritanceLevelKind::Prefab;
				Prefab.DisplayName = TEXT("P_Truck");
				Prefab.Composed.Emplace();
				Prefab.bComponentOperationsRead = true;
				Prefab.Composed->Components.Add(TEXT("Body"), MakeMesh()).Payload = FInstancedStruct::Make(FEntityMetaDataViewerTestValue());
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& PrefabBody = Prefab.Components.Add(TEXT("Body"));
				PrefabBody.Operation = EOverriddenPropertyOperation::Modified;
				PrefabBody.SetPaths.Add(MakeWritten(TEXT("CastShadow")));

				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const FString MeshStruct = FEntityMetaDataMeshComponentValues::StaticStruct()->GetStructCPPName();
				const Editor::Viewer::FGridRow* CastShadow = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, TEXT("Body"), MeshStruct, TEXT("CastShadow"));
				if (!TestNotNull(TEXT("The CastShadow metadata field row"), CastShadow))
				{
					return;
				}
				TestTrue(TEXT("P_Truck wrote it, stale at its level: an alert"), CastShadow->Cells[2].State == Editor::Viewer::EGridCellState::Alert);
				TestTrue(TEXT("Truck_1 not stale: no alert"), CastShadow->Cells[1].State != Editor::Viewer::EGridCellState::Alert);
				TestTrue(TEXT("The composed value, Truck_1's: no alert"), CastShadow->Cells[0].State != Editor::Viewer::EGridCellState::Alert);
			});

			It("MarksTheFieldsWhoseValueALevelChanged", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Body's value: "a" in the class defaults, "base" from P_TruckBase (which adds the component), "inst" from Truck_1 (which modifies it)
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::Modified);
				auto SetBody = [Name](FEntityMetaDataComposedRecord& InOutRecord, const TCHAR* InValue)
				{
					FEntityMetaDataViewerTestFlatEntry Body;
					Body.Value = InValue;
					InOutRecord.Components.FindChecked(Name).Payload = FInstancedStruct::Make(Body);
				};
				SetBody(*Records.Composed, TEXT("inst"));
				SetBody(*Records.Levels[0].Composed, TEXT("inst"));
				SetBody(*Records.Levels[1].Composed, TEXT("base"));
				SetBody(*Records.Levels[2].Composed, TEXT("base"));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Value = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Value"));
				if (!TestNotNull(TEXT("A row for Titled[Body].Value"), Value))
				{
					return;
				}
				TestTrue(TEXT("Truck_1 modified the component and changed Body's value: marked at Truck_1"), Value->Cells[1].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("The written tooltip says the level changed the component and the value"), Value->Cells[1].Tooltip.ToString().Contains(TEXT("This level changed the component, and this value")));
				TestTrue(TEXT("P_Truck does not touch the component: nothing marked, greyed"), Value->Cells[2].State == Editor::Viewer::EGridCellState::NotTouched && Value->Cells[2].bGreyed);
				TestTrue(TEXT("P_TruckBase added the component with a value away from the class default: marked"), Value->Cells[3].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("Composed: from Truck_1, the nearest level that changed the value"), Value->Cells[0].SourceLevel == 0 && Value->Cells[0].Value == TEXT("inst"));
				// Roughness is 0.5 at every level and in the class defaults: no level changed it, although two levels changed the component
				TestNull(TEXT("Roughness, changed at no level: no row by default"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness")));
				Editor::Viewer::FGridOptions ShowInherited;
				ShowInherited.bShowInheritedFields = true;
				Grid.Build(Records, ShowInherited);
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				TestTrue(TEXT("Show inherited fields: Roughness, marked at no level, from the class defaults"), Roughness != nullptr && Roughness->bInheritedOnly && Roughness->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched && Roughness->Cells[3].State == Editor::Viewer::EGridCellState::NotTouched && Roughness->Cells[0].Bar == Editor::Viewer::EGridCellBar::ClassDefaults);

				Grid.Build(MakeFlatValuesRecords(EOverriddenPropertyOperation::Remove), Editor::Viewer::FGridOptions());
				Value = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Value"));
				TestTrue(TEXT("Truck_1 removed the component: nothing marked at Truck_1"), Value == nullptr || Value->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched);

				Read::FEntityInheritanceLevelsReport Untouched = MakeFlatValuesRecords(EOverriddenPropertyOperation::None);
				Untouched.Levels.RemoveAt(2);
				Grid.Build(Untouched, Editor::Viewer::FGridOptions());
				TestNull(TEXT("No level changes the component: no field row by default"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Value")));
				Editor::Viewer::FGridOptions Inherited;
				Inherited.bShowInheritedFields = true;
				Grid.Build(Untouched, Inherited);
				Value = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Value"));
				if (TestNotNull(TEXT("Show inherited fields: the row, by its label"), Value))
				{
					TestTrue(TEXT("Marked inherited, no level marked"), Value->bInheritedOnly && Value->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched && Value->Cells[2].State == Editor::Viewer::EGridCellState::NotTouched);
					TestTrue(TEXT("Composed and Class defaults matched to the row by its label"), Value->Cells[0].Value == TEXT("a") && Value->Cells[3].Value == TEXT("a"));
				}
			});

			It("ListsStructFieldsByTitleKeyAndDepth", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Every field at its class default at every level: the inherited fields shown, so that each field has its row
				Editor::Viewer::FGridOptions ShowInherited;
				ShowInherited.bShowInheritedFields = true;
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeFlatValuesRecords(EOverriddenPropertyOperation::Modified), ShowInherited);
				const Editor::Viewer::FGridRow* Body = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Value"));
				const Editor::Viewer::FGridRow* Glass = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Glass].Value"));
				TestTrue(TEXT("An array with a TitleProperty: one group per element, labeled by its title"), Body != nullptr && Glass != nullptr && Body->Cells[0].Value == TEXT("a") && Glass->Cells[0].Value == TEXT("b"));
				TestNull(TEXT("The title property gets no row of its own"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body].Title")));
				const Editor::Viewer::FGridRow* Untitled = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Untitled[0].Value"));
				TestTrue(TEXT("An array without a TitleProperty: labeled by index, every field listed"), Untitled != nullptr && Untitled->Cells[0].Value == TEXT("c") && UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Untitled[0].Title")) != nullptr);
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				TestTrue(TEXT("A map keyed by names: one row per key"), Roughness != nullptr && Roughness->Cells[0].Value.StartsWith(TEXT("0.5")));
				const Editor::Viewer::FGridRow* Translation = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Nested.Transform.Translation"));
				TestTrue(TEXT("A struct inside a struct: listed field by field at any depth"), Translation != nullptr && Translation->Cells[0].Value.Contains(TEXT("X=1.000000")));
				const Editor::Viewer::FGridRow* Parent = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Titled[Body]"));
				TestTrue(TEXT("The element's row holds its fields, each labeled by the rest of its path"), Parent != nullptr && Body != nullptr && Parent->Children.ContainsByPredicate([Body](const TSharedPtr<Editor::Viewer::FGridRow>& Row) { return Row.Get() == Body; }) && Body->Label.ToString() == TEXT("Value"));
			});

			It("NamesTheLevelThatDropsAFieldAsItsSource", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Roughness: 0.5 in the class defaults, 0.75 from P_TruckBase (which adds the component), and absent at Truck_1, which modifies the
				// component so that it no longer has the field (as an instance putting another material without that parameter in a slot)
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::Modified);
				auto SetTitle = [Name](FEntityMetaDataComposedRecord& InOutRecord, const TCHAR* InTitle)
				{
					FEntityMetaDataViewerTestFlatEntry Body;
					Body.Title = FName(InTitle);
					Body.Value = TEXT("a");
					InOutRecord.Components.FindChecked(Name).Payload = FInstancedStruct::Make(Body);
				};
				SetTitle(*Records.Composed, TEXT("WithoutRoughness"));
				SetTitle(*Records.Levels[0].Composed, TEXT("WithoutRoughness"));
				SetTitle(*Records.Levels[1].Composed, TEXT("Rough"));
				SetTitle(*Records.Levels[2].Composed, TEXT("Rough"));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (!TestNotNull(TEXT("A row for Scalars.Roughness"), Roughness))
				{
					return;
				}
				TestTrue(TEXT("P_TruckBase added the component with 0.75: marked"), Roughness->Cells[3].State == Editor::Viewer::EGridCellState::Written && Roughness->Cells[3].Value.StartsWith(TEXT("0.75")));
				TestTrue(TEXT("Composed: no value, as the composed record has none"), Roughness->Cells[0].Value.IsEmpty());
				TestEqual(TEXT("Composed: from Truck_1, the level that dropped the field, not P_TruckBase"), Roughness->Cells[0].SourceLevel, 0);
				TestTrue(TEXT("Truck_1: marked, the tooltip says the level no longer has the value"), Roughness->Cells[1].State == Editor::Viewer::EGridCellState::Written && Roughness->Cells[1].Tooltip.ToString().Contains(TEXT("no longer has this value")));
				TestTrue(TEXT("Truck_1: the source bar"), Roughness->Cells[1].Bar == Editor::Viewer::EGridCellBar::Level && Roughness->Cells[3].Bar != Editor::Viewer::EGridCellBar::Level);
			});

			It("GivesAFieldOnlyTheClassDefaultsHoldARowWhereALevelDropsIt", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Roughness: 0.5 in the class defaults, and absent at every level: P_TruckBase adds the component without it (as a prefab putting
				// a material without that parameter in a slot), and the two nearer levels leave the component as it is
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::None);
				FEntityMetaDataViewerTestFlatEntry WithoutRoughness;
				WithoutRoughness.Title = FName(TEXT("WithoutRoughness"));
				WithoutRoughness.Value = TEXT("a");
				Records.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(WithoutRoughness);
				for (Read::FEntityInheritanceLevelsReport::FLevel& Level : Records.Levels)
				{
					Level.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(WithoutRoughness);
				}
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (!TestNotNull(TEXT("A row for Scalars.Roughness, which only the class defaults hold"), Roughness))
				{
					return;
				}
				TestTrue(TEXT("P_TruckBase added the component without the field: marked, the tooltip says the level no longer has the value"), Roughness->Cells[3].State == Editor::Viewer::EGridCellState::Written && Roughness->Cells[3].Tooltip.ToString().Contains(TEXT("no longer has this value")));
				TestEqual(TEXT("Composed: from P_TruckBase, the level that dropped the field"), Roughness->Cells[0].SourceLevel, 2);
				TestTrue(TEXT("Composed: no value; Class defaults: 0.5"), Roughness->Cells[0].Value.IsEmpty() && Roughness->Cells.Last().Value.StartsWith(TEXT("0.5")));
			});

			It("StartsAComponentAddedAgainFromTheClassDefaults", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Roughness: 0.5 in the class defaults. P_TruckBase adds the component with 0.75, P_Truck removes the component, and Truck_1 adds a
				// new component of that name, with 0.75 too: Truck_1 wrote that value, P_TruckBase's went with the removed component
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::Add);
				FEntityMetaDataViewerTestFlatEntry Rough;
				Rough.Title = FName(TEXT("Rough"));
				Rough.Value = TEXT("a");
				Records.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				Records.Levels[0].Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				Records.Levels[2].Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				Records.Levels[1].Composed->Components.Remove(Name);
				Records.Levels[1].ComponentRemovals.Add(Name);
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (!TestNotNull(TEXT("A row for Scalars.Roughness"), Roughness))
				{
					return;
				}
				TestTrue(TEXT("Truck_1: marked, 0.75 against the class default, not against the removed component's 0.75"), Roughness->Cells[1].State == Editor::Viewer::EGridCellState::Written && Roughness->Cells[1].Value.StartsWith(TEXT("0.75")));
				TestEqual(TEXT("Composed: from Truck_1, not from P_TruckBase"), Roughness->Cells[0].SourceLevel, 0);
				TestTrue(TEXT("Truck_1: the source bar, none on P_TruckBase"), Roughness->Cells[1].Bar == Editor::Viewer::EGridCellBar::Level && Roughness->Cells[3].Bar != Editor::Viewer::EGridCellBar::Level);
				TestTrue(TEXT("P_TruckBase still shows what it wrote"), Roughness->Cells[3].State == Editor::Viewer::EGridCellState::Written);
			});

			It("ForgetsALevelNotReadFartherThanARemoval", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Roughness: 0.5 in the class defaults. P_TruckBase's component operations could not be read, and its component holds 0.75.
				// P_Truck removes the component, and Truck_1 adds a new component of that name that leaves Roughness at 0.5: P_TruckBase's
				// component went with the removal, so the class default is the source, and it is known
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::Add);
				FEntityMetaDataViewerTestFlatEntry Rough;
				Rough.Title = FName(TEXT("Rough"));
				Rough.Value = TEXT("a");
				Records.Levels[2].Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				Records.Levels[2].bComponentOperationsRead = false;
				Records.Levels[1].Composed->Components.Remove(Name);
				Records.Levels[1].ComponentRemovals.Add(Name);
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				TestNull(TEXT("No row for Scalars.Roughness: no level that counts sets it"), UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness")));
				Editor::Viewer::FGridOptions ShowInherited;
				ShowInherited.bShowInheritedFields = true;
				Grid.Build(Records, ShowInherited);
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (TestNotNull(TEXT("The row, with the inherited fields shown"), Roughness))
				{
					TestTrue(TEXT("P_TruckBase, operations not read: undetermined"), Roughness->Cells[3].State == Editor::Viewer::EGridCellState::Undetermined);
					TestTrue(TEXT("Composed: the class default, not undetermined"), Roughness->bInheritedOnly && Roughness->Cells[0].State != Editor::Viewer::EGridCellState::Undetermined && Roughness->Cells[0].Value.StartsWith(TEXT("0.5")));
				}
			});

			It("LeavesTheSourceUndeterminedWhereANearerLevelWasNotRead", [this]()
			{
				const FScopedFlatValuesReader Reader;
				const FString Struct = FEntityMetaDataViewerTestFlatValues::StaticStruct()->GetStructCPPName();
				const FName Name(FlatComponentName);
				// Roughness: 0.5 in the class defaults, 0.75 from P_TruckBase (which adds the component). Truck_1's component operations could not
				// be read: Truck_1 may have written the value too
				Read::FEntityInheritanceLevelsReport Records = MakeFlatValuesRecords(EOverriddenPropertyOperation::None);
				FEntityMetaDataViewerTestFlatEntry Rough;
				Rough.Title = FName(TEXT("Rough"));
				Rough.Value = TEXT("a");
				Records.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				for (Read::FEntityInheritanceLevelsReport::FLevel& Level : Records.Levels)
				{
					Level.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(Rough);
				}
				Records.Levels[0].bComponentOperationsRead = false;
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (!TestNotNull(TEXT("A row for Scalars.Roughness"), Roughness))
				{
					return;
				}
				TestTrue(TEXT("P_TruckBase: marked"), Roughness->Cells[3].State == Editor::Viewer::EGridCellState::Written);
				TestTrue(TEXT("Truck_1, operations not read: undetermined"), Roughness->Cells[1].State == Editor::Viewer::EGridCellState::Undetermined);
				TestTrue(TEXT("Composed: undetermined, P_TruckBase not claimed as the source"), Roughness->Cells[0].State == Editor::Viewer::EGridCellState::Undetermined && Roughness->Cells[0].Bar != Editor::Viewer::EGridCellBar::Level && Roughness->Cells[0].SourceLevel == INDEX_NONE);
				TestTrue(TEXT("Composed: the tooltip names the level known to write it"), Roughness->Cells[0].Tooltip.ToString().Contains(TEXT("P_TruckBase writes it")));

				// The level not read is farther than the writer: the writer is the source
				Records.Levels[0].bComponentOperationsRead = true;
				Records.Levels[0].Components.Add(Name).Operation = EOverriddenPropertyOperation::Modified;
				FEntityMetaDataViewerTestFlatEntry WithoutRoughness;
				WithoutRoughness.Title = FName(TEXT("WithoutRoughness"));
				WithoutRoughness.Value = TEXT("a");
				Records.Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(WithoutRoughness);
				Records.Levels[0].Composed->Components.FindChecked(Name).Payload = FInstancedStruct::Make(WithoutRoughness);
				Records.Levels[1].bComponentOperationsRead = false;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				Roughness = UE::EntityMetaData::Tests::Viewer::FindMetaDataFieldRow(Grid, Name, Struct, TEXT("Scalars.Roughness"));
				if (TestNotNull(TEXT("The row, with Truck_1 dropping the field"), Roughness))
				{
					TestTrue(TEXT("Composed: from Truck_1, nearer than the level not read"), Roughness->Cells[0].SourceLevel == 0 && Roughness->Cells[0].Bar == Editor::Viewer::EGridCellBar::Level);
				}
			});

			It("NamesTheComponentInItsRowTooltip", [this]()
			{
				Editor::Viewer::FGridModel Grid;
				Grid.Build(MakeTruckRecords(), Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Body = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Body"));
				if (TestNotNull(TEXT("Body's component row"), Body))
				{
					TestTrue(TEXT("The tooltip starts with the component's name: the label may be cut"), Body->Tooltip.ToString().StartsWith(TEXT("Body")));
				}
			});

			It("SeesAValueSetWholeAroundAValueInTheSavedRecordsView", [this]()
			{
				// P_TruckLite saves Speed.Value (a member of a struct), Truck_1 then saves the whole struct Speed
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[1].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Speed.Value")));
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Speed")));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, MakeSavedRecordsOptions());
				const Editor::Viewer::FGridRow* Speed = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Speed"));
				const Editor::Viewer::FGridRow* Value = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Speed.Value"));
				if (!TestNotNull(TEXT("A row for Speed"), Speed) || !TestNotNull(TEXT("A row for Speed.Value"), Value))
				{
					return;
				}
				TestTrue(TEXT("Speed: written at Truck_1, written inside at P_TruckLite"), Speed->Cells[0].State == Editor::Viewer::EGridCellState::Written && Speed->Cells[1].State == Editor::Viewer::EGridCellState::WrittenInside);
				TestTrue(TEXT("Speed.Value: written at P_TruckLite"), Value->Cells[1].State == Editor::Viewer::EGridCellState::Written && Value->Cells[1].SourceLevel == 1);
				TestTrue(TEXT("Speed.Value at Truck_1: the level's as a whole (inside the struct it saved whole), not 'not set'"), Value->Cells[0].State == Editor::Viewer::EGridCellState::SetWhole && Value->Cells[0].Tooltip.ToString().Contains(TEXT("Inside a value this level set whole")));
				TestEqual(TEXT("Speed.Value at Truck_1: Truck_1 is the nearest writer"), Value->Cells[0].SourceLevel, 0);

				// A container changed element by element around the value does not make the value the level's
				Read::FEntityInheritanceLevelsReport Modified = MakeTruckRecords();
				Modified.Levels[1].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Speed.Value")));
				Modified.Levels[0].Components[TEXT("Body")].SetPaths.Add(
				{
					.Path = FEntityMetaDataRecordPath::Parse(TEXT("Speed")),
					.Operation = EOverriddenPropertyOperation::Modified,
				});
				Grid.Build(Modified, MakeSavedRecordsOptions());
				Value = UE::EntityMetaData::Tests::Viewer::FindPropertyRow(Grid, TEXT("Body"), TEXT("Speed.Value"));
				TestTrue(TEXT("Speed changed element by element at Truck_1: Speed.Value not touched there, P_TruckLite its nearest writer"), Value != nullptr && Value->Cells[0].State == Editor::Viewer::EGridCellState::NotTouched && Value->Cells[0].SourceLevel == 1);
			});

			It("SeesAnArraySetWholeAroundOneOfItsElementsInTheSavedRecordsView", [this]()
			{
				// P_TruckLite saves the whole array Details (Replace), Truck_1 then saves the Scale of its element D0. The element's path
				// "Details[D0].Scale" has the segment "Details[D0]", not "Details": it is inside the array all the same
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[1].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Details")));
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Details[D0].Scale")));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, MakeSavedRecordsOptions());
				const auto FindByPath = [&Grid](const TCHAR* InPath)
				{
					const FEntityMetaDataRecordPath Path = FEntityMetaDataRecordPath::Parse(InPath);
					return UE::EntityMetaData::Tests::Viewer::FindGridRow(Grid.GetRootRows(), [&Path](const Editor::Viewer::FGridRow& Row)
					{
						return Row.Kind == Editor::Viewer::EGridRowKind::Property && Row.Component == TEXT("Body") && Row.Path == Path;
					});
				};
				const Editor::Viewer::FGridRow* Details = FindByPath(TEXT("Details"));
				const Editor::Viewer::FGridRow* Element = FindByPath(TEXT("Details[D0]"));
				const Editor::Viewer::FGridRow* Scale = FindByPath(TEXT("Details[D0].Scale"));
				if (!TestNotNull(TEXT("A row for Details"), Details) || !TestNotNull(TEXT("A row for Details[D0]"), Element) || !TestNotNull(TEXT("A row for Details[D0].Scale"), Scale))
				{
					return;
				}
				TestTrue(TEXT("Details: written at P_TruckLite, written inside at Truck_1 (its element D0)"), Details->Cells[1].State == Editor::Viewer::EGridCellState::Written && Details->Cells[0].State == Editor::Viewer::EGridCellState::WrittenInside);
				TestTrue(TEXT("Details[D0] at P_TruckLite: the level's as a whole (an element of the array it saved whole)"), Element->Cells[1].State == Editor::Viewer::EGridCellState::SetWhole && Element->Cells[1].SourceLevel == 1);
				TestTrue(TEXT("Details[D0].Scale at P_TruckLite: the level's as a whole, P_TruckLite its nearest writer"), Scale->Cells[1].State == Editor::Viewer::EGridCellState::SetWhole && Scale->Cells[1].SourceLevel == 1);
				TestTrue(TEXT("Details[D0].Scale: written at Truck_1"), Scale->Cells[0].State == Editor::Viewer::EGridCellState::Written && Scale->Cells[0].SourceLevel == 0);

				// An array changed element by element does not make its elements' values the level's
				Read::FEntityInheritanceLevelsReport Modified = MakeTruckRecords();
				Modified.Levels[1].Components[TEXT("Body")].SetPaths.Add(
				{
					.Path = FEntityMetaDataRecordPath::Parse(TEXT("Details")),
					.Operation = EOverriddenPropertyOperation::Modified,
				});
				Modified.Levels[0].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Details[D0].Scale")));
				Grid.Build(Modified, MakeSavedRecordsOptions());
				Scale = FindByPath(TEXT("Details[D0].Scale"));
				TestTrue(TEXT("Details changed element by element at P_TruckLite: Details[D0].Scale not touched there"), Scale != nullptr && Scale->Cells[1].State == Editor::Viewer::EGridCellState::NotTouched && Scale->Cells[1].SourceLevel == INDEX_NONE);
			});

			It("ShowsALevelsOwnComponentUnderANameItRemoves", [this]()
			{
				// Truck_1 removes the Horn it inherits and holds a Horn of its own (compose renamed Truck_1's component into the removed name):
				// the level's own component is shown, its removal named in the tooltip; Headlight, only removed, stays removed
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& OwnHorn = Records.Levels[0].Components[TEXT("Horn")];
				OwnHorn.Operation = EOverriddenPropertyOperation::Add;
				OwnHorn.SavedName = TEXT("Horn_0");
				Records.Levels[0].ComponentRemovals.Add(TEXT("Horn"));
				Editor::Viewer::FGridModel Grid;
				Grid.Build(Records, Editor::Viewer::FGridOptions());
				const Editor::Viewer::FGridRow* Horn = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Horn"));
				const Editor::Viewer::FGridRow* Headlight = UE::EntityMetaData::Tests::Viewer::FindComponentRow(Grid, TEXT("Headlight"));
				if (!TestNotNull(TEXT("A row for Horn"), Horn) || !TestNotNull(TEXT("A row for Headlight"), Headlight))
				{
					return;
				}
				TestTrue(TEXT("Horn at Truck_1: the component Truck_1 added, not a removal"), Horn->Cells[1].State == Editor::Viewer::EGridCellState::Added);
				TestTrue(TEXT("Horn at Truck_1: the tooltip names the removal and the saved name"), Horn->Cells[1].Tooltip.ToString().Contains(TEXT("Also removed at this level")) && Horn->Cells[1].Tooltip.ToString().Contains(TEXT("Saved as 'Horn_0'")));
				TestTrue(TEXT("Horn: composed, not removed"), Horn->Cells[0].State != Editor::Viewer::EGridCellState::Removed);
				TestTrue(TEXT("Headlight at Truck_1: removed"), Headlight->Cells[1].State == Editor::Viewer::EGridCellState::Removed && Headlight->Cells[1].Tooltip.ToString().Contains(TEXT("Removed at this level")));
			});
		});

		Describe("SEntityMetaDataViewer", [this]()
		{
			BeforeEach([this]()
			{
				EnableSubsystems();
			});

			AfterEach([this]()
			{
				DisableSubsystems();
			});

			It("ShowsTheEditorWorldStore", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				UEntityWorldMetaDataResolvedTree* ResolvedTree = UEntityWorldMetaDataResolvedTree::Get(EditorWorld);
				if (!FSlateApplication::IsInitialized() || !ResolvedTree || !ResolvedTree->HasTree())
				{
					AddError(TEXT("No Slate application or no UEntityWorldMetaDataResolvedTree on the editor world"));
					return;
				}

				const TSharedRef<Editor::Viewer::SEntityMetaDataViewer> Viewer = SNew(Editor::Viewer::SEntityMetaDataViewer);
				// The tree lists what loading builds: one item per node of the resolved entity tree, plus the removed entities it lists
				TestEqual(TEXT("One item per node of the resolved entity tree, and per removed entity listed"), Viewer->GetModel().Num(), ResolvedTree->GetTree()->Num() + Viewer->GetModel().NumRemoved());
			});

			// A hand-made store's tree shown by the viewer: a change set that reaches the selected X through its parent A updates A's row in
			// place and reads X again, X staying selected; a change set that does not reach X leaves the side panel as it is
			It("FollowsTheTreesChangeSets", [this]()
			{
				if (!FSlateApplication::IsInitialized())
				{
					AddError(TEXT("No Slate application"));
					return;
				}
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				Read::FResolvedEntityTree Tree(Store, nullptr);
				FollowAnnouncements(Store, Tree);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				const TSharedRef<Editor::Viewer::SEntityMetaDataViewer> Viewer = SNew(Editor::Viewer::SEntityMetaDataViewer);
				Viewer->SetTreeForTests(&Tree);
				ON_SCOPE_EXIT
				{
					Viewer->SetTreeForTests(nullptr);
				};
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> A = Viewer->GetModel().FindItem(FSoftObjectPath(APath));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> X = Viewer->GetModel().FindItem(FSoftObjectPath(XPath));
				if (!TestTrue(TEXT("A and X"), A.IsValid() && X.IsValid()))
				{
					return;
				}
				Viewer->SelectItemForTests(X);
				TestTrue(TEXT("X selected"), Viewer->GetSelectedItem() == X);
				auto CellText = [](const TSharedRef<SWidget>& InCell)
				{
					return StaticCastSharedRef<STextBlock>(InCell)->GetText().ToString();
				};
				const TSharedRef<SWidget> AMetadata = Viewer->MakeRowCellForTests(A, FName(TEXT("Metadata")));
				const TSharedRef<SWidget> AClass = Viewer->MakeRowCellForTests(A, FName(TEXT("Class")));
				TestEqual(TEXT("Before: A's row shows one metadata struct"), CellText(AMetadata), FString(TEXT("1")));
				TestEqual(TEXT("Before: A's row shows its class"), CellText(AClass), FString(TEXT("Prefab_C")));

				// The world package saved again with A of another class and with a second metadata struct: A is dirty with its subtree (its class
				// changed)
				FPackageContents World = MakeWorld();
				World.Entities[1].ClassPath = FTopLevelAssetPath(TEXT("/Temp/Prefab2.Prefab2_C"));
				World.Entities[1].Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(FEntityMetaDataSavedRecord());
				int32 NumRefreshes = Viewer->GetNumDetailsRefreshesForTests();
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				ApplyToTree(Store, Changes, Tree);
				TestTrue(TEXT("A and X keep their items"), Viewer->GetModel().FindItem(FSoftObjectPath(APath)) == A && Viewer->GetModel().FindItem(FSoftObjectPath(XPath)) == X);
				TestEqual(TEXT("A's row shows its new metadata count"), CellText(AMetadata), FString(TEXT("2")));
				TestEqual(TEXT("A's row shows its new class"), CellText(AClass), FString(TEXT("Prefab2_C")));
				TestTrue(TEXT("X stays selected"), Viewer->GetSelectedItem() == X);
				TestTrue(TEXT("X, under A, read again"), Viewer->GetNumDetailsRefreshesForTests() > NumRefreshes);

				// B, a child of A beside X, gains a metadata struct: B is dirty alone, X is not reached
				World.Entities[2].Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(FEntityMetaDataSavedRecord());
				NumRefreshes = Viewer->GetNumDetailsRefreshesForTests();
				FEntityMetaDataChanges BChanges;
				Store.ApplyPackage(World, &BChanges);
				ApplyToTree(Store, BChanges, Tree);
				TestEqual(TEXT("X not read again"), Viewer->GetNumDetailsRefreshesForTests(), NumRefreshes);
				TestTrue(TEXT("X still selected"), Viewer->GetSelectedItem() == X);
			});

			// The path clash of ListsARecordNotCreatedWhosePathAnotherItemHas in the viewer (B's own record removes C, which B's package also saves,
			// with C's child D): the side panel reads each selected item's own record, never the record at its path. The removed child at B.C has no
			// record; the record C, selected, keeps its selection across a rebuild (by its store entity id, the removed child holding the path), and is
			// read again when its record changes in place, which no node of the tree reaches
			It("ReadsTheSelectedItemsOwnRecordWhereItsPathClashes", [this]()
			{
				if (!FSlateApplication::IsInitialized())
				{
					AddError(TEXT("No Slate application"));
					return;
				}
				const FString B = FString(LevelPath) + TEXT(".B");
				const FString C = B + TEXT(".C");
				const FString D = C + TEXT(".D");
				auto MakeClashWorld = [&B, &C, &D](int32 InNumMetadataOfC)
				{
					FPackageContents World;
					World.PackageName = FName(WorldPackage);
					AddEntity(World, LevelPath);
					FEntityMetaDataSavedRecord Removing;
					Removing.Decoded.RemovedEntities.Add(FName(TEXT("C")));
					AddEntity(World, *B).Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Removing);
					auto& CEntity = AddEntity(World, *C);
					for (int32 Index = 0; Index < InNumMetadataOfC; ++Index)
					{
						CEntity.Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(FEntityMetaDataSavedRecord());
					}
					AddEntity(World, *D);
					return World;
				};
				FEntityMetaDataStore Store;
				// C saves one metadata struct: the side panel shows it (no message in place of the record)
				Store.ApplyPackage(MakeClashWorld(1));
				Read::FResolvedEntityTree Tree(Store, nullptr);
				FollowAnnouncements(Store, Tree);
				Read::FResolvedEntityTreeOwnerAccess::Build(Tree);
				const TSharedRef<Editor::Viewer::SEntityMetaDataViewer> Viewer = SNew(Editor::Viewer::SEntityMetaDataViewer);
				Viewer->SetTreeForTests(&Tree);
				ON_SCOPE_EXIT
				{
					Viewer->SetTreeForTests(nullptr);
				};
				Viewer->SetShowStoreEntitiesNotCreated(true);
				const FEntityMetaDataId CId = Store.FindEntity(FSoftObjectPath(C));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Removed = Viewer->GetModel().FindItem(FSoftObjectPath(C));
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> CItem = Viewer->GetModel().FindNotCreatedItem(CId);
				if (!TestTrue(TEXT("The removed child at B.C and the record C"), Removed.IsValid() && Removed->bRemoved && CItem.IsValid() && CItem != Removed))
				{
					return;
				}

				Viewer->SelectItemForTests(Removed);
				TestTrue(TEXT("The removed child selected"), Viewer->GetSelectedItem() == Removed);
				TestTrue(TEXT("The removed child: the side panel says it is removed, with no record"), Viewer->GetDetailsMessages().Num() == 1 && Viewer->GetDetailsMessages()[0].ToString().Contains(TEXT("removed")));

				Viewer->SelectItemForTests(CItem);
				TestTrue(TEXT("The record C selected"), Viewer->GetSelectedItem() == CItem);
				TestTrue(TEXT("The record C: the side panel shows C's record (no message in place of it)"), Viewer->GetDetailsMessages().IsEmpty());
				TestTrue(TEXT("The record C: the grid's line names C"), Viewer->GetGridHeaderText().ToString().Contains(TEXT("C")));

				Viewer->Rebuild();
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> CAfterRebuild = Viewer->GetModel().FindNotCreatedItem(CId);
				TestTrue(TEXT("After a rebuild: the record C still selected, not the removed child at its path"), CAfterRebuild.IsValid() && Viewer->GetSelectedItem() == CAfterRebuild);
				TestTrue(TEXT("After a rebuild: the side panel still shows C's record"), Viewer->GetDetailsMessages().IsEmpty());

				// C's record changes in place (a second metadata struct): no node is bound to it, so the tree broadcasts nothing, and the viewer,
				// told of the store's change set, reads the side panel again at its next tick
				const int32 NumRefreshes = Viewer->GetNumDetailsRefreshesForTests();
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(MakeClashWorld(2), &Changes);
				TestTrue(TEXT("C's record updated in place"), Store.FindEntity(FSoftObjectPath(C)) == CId && Changes.Updated.Contains(CId));
				Viewer->NotifyStoreChangedForTests(Store, Changes);
				ApplyToTree(Store, Changes, Tree);
				Viewer->ApplyStoreChangesForTests();
				TestTrue(TEXT("C's record changed: still selected"), Viewer->GetSelectedItem() == CAfterRebuild);
				TestTrue(TEXT("C's record changed: the side panel read it again"), Viewer->GetNumDetailsRefreshesForTests() > NumRefreshes);
				TestEqual(TEXT("C's record changed: its item shows its metadata count"), CAfterRebuild.IsValid() ? CAfterRebuild->NumMetadataStructs : -1, 2);

				// The option off hides the selected record C: nothing is selected (not the removed child at C's path), the selection is kept, and
				// the record C is selected again with the option back on
				Viewer->SetShowStoreEntitiesNotCreated(false);
				TestNull(TEXT("Option off: nothing selected, not the removed child at C's path"), Viewer->GetSelectedItem().Get());
				TestEqual(TEXT("Option off: the selection is kept"), Viewer->GetSelectedPath(), FSoftObjectPath(C));
				Viewer->SetShowStoreEntitiesNotCreated(true);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> CBack = Viewer->GetModel().FindNotCreatedItem(CId);
				TestTrue(TEXT("Option on again: the record C selected again"), CBack.IsValid() && Viewer->GetSelectedItem() == CBack);

				// Another store shown (as after a map change): its third entity, Q, is a record loading does not create, with the store entity id
				// C had in the first store. C's remembered id does not select Q: the id is forgotten with the store, and Q is not at C's path
				const FString P = FString(LevelPath) + TEXT(".P");
				const FString Q = P + TEXT(".Q");
				FPackageContents OtherWorld;
				OtherWorld.PackageName = FName(WorldPackage);
				AddEntity(OtherWorld, LevelPath);
				AddEntity(OtherWorld, *P);
				AddEntity(OtherWorld, *Q);
				FEntityMetaDataStore OtherStore;
				OtherStore.ApplyPackage(OtherWorld);
				const FEntityMetaDataId QId = OtherStore.FindEntity(FSoftObjectPath(Q));
				OtherStore.AddEntityIssue(QId, EIssue::TemplateChildMissing);
				Read::FResolvedEntityTree OtherTree(OtherStore, nullptr);
				Read::FResolvedEntityTreeOwnerAccess::Build(OtherTree);
				TestTrue(TEXT("Q has the store entity id C has in the first store"), QId == CId);
				Viewer->SetTreeForTests(&OtherTree);
				const TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> QItem = Viewer->GetModel().FindNotCreatedItem(QId);
				TestTrue(TEXT("Other store: Q is listed as not created"), QItem.IsValid() && QItem->bNotCreated);
				TestTrue(TEXT("Other store: Q is not selected through C's id"), !QItem.IsValid() || Viewer->GetSelectedItem() != QItem);
				TestNull(TEXT("Other store: nothing at C's path is selected"), Viewer->GetSelectedItem().Get());
				Viewer->SetTreeForTests(&Tree);
			});

			It("ExpandsEveryGridRowWithAutoExpand", [this]()
			{
				if (!FSlateApplication::IsInitialized())
				{
					AddError(TEXT("No Slate application"));
					return;
				}
				// A value inside a struct: a row with children under the component row, in the Saved records view; P_TruckLite saved a value
				// of Headlight, so the removed Headlight has a row under it
				Read::FEntityInheritanceLevelsReport Records = MakeTruckRecords();
				Records.Levels[0].Components[TEXT("Body")].SetPaths.Add(MakeWritten(TEXT("Inner.Value")));
				Read::FEntityInheritanceLevelsReport::FLevel::FComponent& LiteHeadlight = Records.Levels[1].Components.Add(TEXT("Headlight"));
				LiteHeadlight.Operation = EOverriddenPropertyOperation::Modified;
				LiteHeadlight.SetPaths.Add(MakeWritten(TEXT("CastShadow")));
				Editor::Viewer::FGridModel Model;
				Model.Build(Records, MakeSavedRecordsOptions());
				const TSharedPtr<Editor::Viewer::FGridRow> Body = FindRowPtr(Model.GetRootRows(), TEXT("Body (Cube_mesh)"));
				const TSharedPtr<Editor::Viewer::FGridRow> Inner = FindRowPtr(Model.GetRootRows(), TEXT("Inner"));
				const TSharedPtr<Editor::Viewer::FGridRow> Headlight = FindRowPtr(Model.GetRootRows(), TEXT("Headlight (Cube_mesh)"));
				if (!TestTrue(TEXT("The component row, the struct row, and the removed Headlight"), Body.IsValid() && Inner.IsValid() && !Inner->Children.IsEmpty() && Headlight.IsValid() && !Headlight->Children.IsEmpty()))
				{
					return;
				}
				const TSharedRef<Editor::Viewer::SEntityMetaDataGrid> Grid = SNew(Editor::Viewer::SEntityMetaDataGrid);
				Grid->SetModel(Model, /*bExpandAll*/ false);
				TestTrue(TEXT("Without: the component open"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Body));
				TestFalse(TEXT("Without: the struct closed"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Inner));
				TestFalse(TEXT("Without: the removed component folded away"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Headlight));
				Grid->SetModel(Model, /*bExpandAll*/ true);
				TestTrue(TEXT("With: the component open"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Body));
				TestTrue(TEXT("With: the struct open"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Inner));
				TestFalse(TEXT("With: the removed component still folded away"), UE::EntityMetaData::Editor::Viewer::FEntityMetaDataGridTestAccess::IsRowExpanded(*Grid, Headlight));
			});

			// The viewer on the editor world, with no test tree: a change set the world's metadata broadcasts reaches the viewer through the
			// binding the viewer made itself, and the viewer shows it against the world's tree. The change set reports the store's first
			// entity updated, as a compose of its values does, or nothing when the store is empty
			It("FollowsTheEditorWorldStoreChanges", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(EditorWorld);
				if (!FSlateApplication::IsInitialized() || !MetaData)
				{
					AddError(TEXT("No Slate application or no UEntityWorldMetaData on the editor world"));
					return;
				}
				const TSharedRef<Editor::Viewer::SEntityMetaDataViewer> Viewer = SNew(Editor::Viewer::SEntityMetaDataViewer);
				TestFalse(TEXT("Nothing to show at first"), Viewer->HasStoreChangesPendingForTests());
				FEntityMetaDataChanges Changes;
				MetaData->GetStore().ForEachEntity([&Changes](FEntityMetaDataId Id)
				{
					if (Changes.Updated.IsEmpty())
					{
						Changes.Updated.Add(Id);
					}
				});
				const int32 NumItems = Viewer->GetModel().Num();
				MetaData->OnStoreChanged().Broadcast(MetaData->GetStore(), Changes);
				TestTrue(TEXT("The world metadata's broadcast reached the viewer"), Viewer->HasStoreChangesPendingForTests());
				Viewer->ApplyStoreChangesForTests();
				TestFalse(TEXT("Shown: nothing left to show"), Viewer->HasStoreChangesPendingForTests());
				TestEqual(TEXT("An update adds and removes no item"), Viewer->GetModel().Num(), NumItems);
			});

			// The tree and grid options: their defaults, the Saved records view with only the entity's level, and "Show removed" off. The viewer
			// shows whatever map is open (a blank map in automated runs, with no prefab child the map does not save), so "Show prefab children
			// the map does not save" is toggled against real content by ManualOnly.EntityMetaData.Viewer.FillsTheGridOnAGeneratedGym (its
			// Case43_UnsavedPrefabChild)
			It("SetsTheTreeAndGridOptions", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!FSlateApplication::IsInitialized() || !UEntityWorldMetaData::Get(EditorWorld))
				{
					AddError(TEXT("No Slate application or no UEntityWorldMetaData on the editor world"));
					return;
				}
				const TSharedRef<Editor::Viewer::SEntityMetaDataViewer> Viewer = SNew(Editor::Viewer::SEntityMetaDataViewer);
				TestTrue(TEXT("Show prefab children the map does not save: on by default"), Viewer->GetShowUnsavedPrefabChildren());
				TestTrue(TEXT("Show removed: on by default"), Viewer->GetShowRemoved());
				TestTrue(TEXT("The Result view by default"), Viewer->GetGridView() == Editor::Viewer::EGridView::Result);
				TestFalse(TEXT("Only this entity's level: off by default"), Viewer->GetOnlyEntityLevel());
				Viewer->SetGridView(Editor::Viewer::EGridView::SavedRecords);
				Viewer->SetOnlyEntityLevel(true);
				TestTrue(TEXT("The Saved records view, only this entity's level"), Viewer->GetGridView() == Editor::Viewer::EGridView::SavedRecords && Viewer->GetOnlyEntityLevel());
				Viewer->SetOnlyEntityLevel(false);
				Viewer->SetGridView(Editor::Viewer::EGridView::Result);
				Viewer->SetShowRemoved(false);
				TestTrue(TEXT("Show removed off: no removed entity listed, and the grid drops the removed components"), Viewer->GetModel().NumRemoved() == 0 && !Viewer->GetShowRemoved());
				Viewer->SetShowRemoved(true);
			});

			It("OpensAsATab", [this]()
			{
				if (!FSlateApplication::IsInitialized())
				{
					AddError(TEXT("No Slate application"));
					return;
				}

				const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(Editor::Viewer::FEntityMetaDataViewerTab::TabId);
				if (TestNotNull(TEXT("The tab spawned"), Tab.Get()))
				{
					Tab->RequestCloseTab();
				}
			});
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
