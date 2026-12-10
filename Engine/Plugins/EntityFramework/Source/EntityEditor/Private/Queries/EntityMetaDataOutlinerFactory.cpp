// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/EntityMetaDataOutlinerFactory.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Columns/EntityMetaDataColumns.h"
#include "Columns/TedsActorMobilityColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementIconOverrideColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/World.h"
#include "EntityWorldMetaDataResolvedTree.h"
#include "HAL/IConsoleManager.h"
#include "MetaDataOutliner/EntityMetaDataNodeColumn.h"
#include "MetaDataOutliner/EntityMetaDataOutlinerIntegration.h"
#include "MetaDataOutliner/EntityMetaDataOutlinerMirror.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/OutlinerEntityMetaDataTextWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMetaDataOutlinerFactory)

namespace UE::EntityEditor::MetaDataOutliner::Private
{
	static TAutoConsoleVariable<bool> CVarOutlinerEnabled(
		TEXT("SceneGraph.EntityMetaData.Outliner.Enabled"), 
		true, 
		TEXT("Shows the entities of the editor worlds that are not loaded in the Scene Graph outliner, from the entity metadata tree. Needs SceneGraph.EntityMetaData.Enabled."), 
		ECVF_Default);
}

const FName UEntityMetaDataOutlinerFactory::TableName = TEXT("Editor_EntityMetaDataTable");

void UEntityMetaDataOutlinerFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility)
{
	// Every column every metadata row gets is in the table, so a row is filled in place when it is created; the columns only some rows get
	// are added once the row exists. The mobility column is never written: the outliner shows its default, as it does for a loaded entity.
	// The package reference is in the table although a row with no package loses it: filled while the row is created, it has its value
	// when what observes it runs (revision control, where it follows the package of every row), and the row is not moved to get it
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	MetaDataTable = DataStorage.RegisterTable<
		FEntityMetaDataTag,
		FEntityMetaDataNodeColumn,
		FTypedElementLabelColumn,
		FTypedElementLabelHashColumn,
		FTypedElementWorldColumn,
		FTypedElementLevelColumn,
		FTypedElementClassTypeInfoColumn,
		FTypedElementTypeInfoDisplayOverrideColumn,
		FTypedElementIconOverrideColumn,
		FEditorDataStorageUObjectIdNameColumn,
		FTedsActorMobilityColumn,
		FTypedElementPackageReference>(TableName);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

void UEntityMetaDataOutlinerFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	AllEntitiesQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementUObjectColumn>()
		.Where()
			.All<FEntityTag>()
		.Compile());

	// The mirror is found from the entity's world, which is not read inside an observer: it is deferred to a game thread command
	DataStorage.RegisterQuery(
		Select(
			TEXT("Link a loaded entity to its entity metadata row"),
			FObserver::OnAdd<FEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle EntityRow, const FTypedElementUObjectColumn& ObjectColumn)
			{
				// No mirror, no link to make. A mirror that starts later is given every loaded entity row of its world (SeedLoadedEntityRows)
				if (Mirrors.IsEmpty())
				{
					return;
				}
				Context.PushCommand([this, EntityRow, Entity = ObjectColumn.Object]()
				{
					HandleEntityRowAdded(EntityRow, Entity.Get());
				});
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	// The mirrors only queue the row here, and change rows in their next pass. No column is read, so that every row with the tag is seen
	DataStorage.RegisterQuery(
		Select(
			TEXT("Give the entity metadata row back when its loaded entity goes away"),
			FObserver::OnRemove<FEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, const RowHandle* Rows)
			{
				for (const RowHandle EntityRow : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					HandleEntityRowRemoved(EntityRow);
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	// A loaded entity row that is hidden hides the metadata rows under it, whoever hides it. The mirrors only queue the row here, and
	// read its tag in their next pass
	DataStorage.RegisterQuery(
		Select(
			TEXT("Hide the entity metadata rows under a loaded entity that is hidden"),
			FObserver::OnAdd<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, const RowHandle* Rows)
			{
				for (const RowHandle EntityRow : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					HandleEntityRowHiddenChanged(EntityRow);
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Show the entity metadata rows under a loaded entity that is shown again"),
			FObserver::OnRemove<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, const RowHandle* Rows)
			{
				for (const RowHandle EntityRow : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					HandleEntityRowHiddenChanged(EntityRow);
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());
}

void UEntityMetaDataOutlinerFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityMetaDataTextWidgetConstructor>(DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Text").GeneratePurposeID()), TColumn<FTypedElementLabelColumn>() && TColumn<FEntityMetaDataTag>());
}

void UEntityMetaDataOutlinerFactory::PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Storage = &DataStorage;

	TreeCreatedHandle = UEntityWorldMetaDataResolvedTree::OnTreeCreated().AddUObject(this, &UEntityMetaDataOutlinerFactory::HandleTreeCreated);
	TreeRemovingHandle = UEntityWorldMetaDataResolvedTree::OnTreeRemoving().AddUObject(this, &UEntityMetaDataOutlinerFactory::HandleTreeRemoving);
	UpdateCompletedHandle = DataStorage.OnUpdateCompleted().AddUObject(this, &UEntityMetaDataOutlinerFactory::HandleUpdateCompleted);
	EndLoadPackageHandle = FCoreUObjectDelegates::OnEndLoadPackage.AddUObject(this, &UEntityMetaDataOutlinerFactory::HandleEndLoadPackage);

	// The worlds opened before TEDS was ready already have their tree
	bWasEnabled = UE::EntityEditor::MetaDataOutliner::Private::CVarOutlinerEnabled.GetValueOnGameThread();
	if (bWasEnabled)
	{
		StartMirrorsForExistingWorlds();
	}
}

void UEntityMetaDataOutlinerFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UEntityWorldMetaDataResolvedTree::OnTreeCreated().Remove(TreeCreatedHandle);
	UEntityWorldMetaDataResolvedTree::OnTreeRemoving().Remove(TreeRemovingHandle);
	DataStorage.OnUpdateCompleted().Remove(UpdateCompletedHandle);
	FCoreUObjectDelegates::OnEndLoadPackage.Remove(EndLoadPackageHandle);
	TreeCreatedHandle.Reset();
	TreeRemovingHandle.Reset();
	UpdateCompletedHandle.Reset();
	EndLoadPackageHandle.Reset();

	// The rows go with the storage
	StopAllMirrors(/*bRemoveRows=*/ false);
	Storage = nullptr;
}

void UEntityMetaDataOutlinerFactory::HandleTreeCreated(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree)
{
	if (!UE::EntityEditor::MetaDataOutliner::Private::CVarOutlinerEnabled.GetValueOnGameThread() || Storage == nullptr || InWorld == nullptr)
	{
		return;
	}
	StartMirror(InWorld, InTree);
}

void UEntityMetaDataOutlinerFactory::HandleTreeRemoving(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree)
{
	// Nothing may be read from the tree or its store here: the mirror only removes its delegates and its rows
	for (int32 Index = Mirrors.Num() - 1; Index >= 0; --Index)
	{
		if (Mirrors[Index]->GetTree() == &InTree)
		{
			const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror> Mirror = Mirrors[Index];
			Mirrors.RemoveAt(Index);
			Mirror->Detach(/*bRemoveRows=*/ true);
		}
	}
}

void UEntityMetaDataOutlinerFactory::HandleUpdateCompleted()
{
	using UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror;

	// Runs on the game thread after the TEDS update, outside every TEDS phase, so the mirrors change rows and the hierarchy directly
	const bool bEnabled = UE::EntityEditor::MetaDataOutliner::Private::CVarOutlinerEnabled.GetValueOnGameThread();
	if (bEnabled != bWasEnabled)
	{
		bWasEnabled = bEnabled;
		if (bEnabled)
		{
			StartMirrorsForExistingWorlds();
		}
		else
		{
			StopAllMirrors(/*bRemoveRows=*/ true);
		}
	}

	if (Mirrors.IsEmpty())
	{
		return;
	}

	// A copy: a mirror's pass could end up removing a world's tree, and with it the mirror
	const TArray<TSharedPtr<FEntityMetaDataOutlinerMirror>> MirrorsToTick = Mirrors;
	bool bFullRefresh = false;
	for (const TSharedPtr<FEntityMetaDataOutlinerMirror>& Mirror : MirrorsToTick)
	{
		// A mirror detached by the pass of another one does nothing
		bFullRefresh |= Mirror->Tick();
	}
	if (bFullRefresh)
	{
		UE::EntityEditor::MetaDataOutliner::RequestFullRefresh();
	}
}

void UEntityMetaDataOutlinerFactory::HandleEndLoadPackage(const FEndLoadPackageContext& InContext)
{
	// The mirrors are only used on the game thread
	if (!IsInGameThread() || Mirrors.IsEmpty())
	{
		return;
	}
	for (const UPackage* Package : InContext.LoadedPackages)
	{
		if (Package == nullptr)
		{
			continue;
		}
		const FName PackageName = Package->GetFName();
		for (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>& Mirror : Mirrors)
		{
			Mirror->OnPackageLoaded(PackageName);
		}
	}
}

void UEntityMetaDataOutlinerFactory::HandleEntityRowAdded(UE::Editor::DataStorage::RowHandle InEntityRow, const UObject* InEntity)
{
	if (InEntity == nullptr || Mirrors.IsEmpty() || Storage == nullptr || !Storage->IsRowAvailable(InEntityRow))
	{
		return;
	}
	// Worlds with no tree (PIE, a prefab editor without metadata) have no mirror
	if (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror> Mirror = FindMirror(InEntity->GetWorld()))
	{
		Mirror->OnEntityRowAdded(InEntityRow, FSoftObjectPath(InEntity));
	}
}

void UEntityMetaDataOutlinerFactory::HandleEntityRowRemoved(UE::Editor::DataStorage::RowHandle InEntityRow)
{
	for (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>& Mirror : Mirrors)
	{
		Mirror->OnEntityRowRemoved(InEntityRow);
	}
}

void UEntityMetaDataOutlinerFactory::HandleEntityRowHiddenChanged(UE::Editor::DataStorage::RowHandle InEntityRow)
{
	for (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>& Mirror : Mirrors)
	{
		Mirror->OnEntityRowHiddenChanged(InEntityRow);
	}
}

void UEntityMetaDataOutlinerFactory::StartMirror(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree)
{
	using UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror;

	check(IsInGameThread());
	if (Storage == nullptr || MetaDataTable == UE::Editor::DataStorage::InvalidTableHandle)
	{
		return;
	}

	// A world keeps one tree at a time; a mirror left from an earlier tree of the same world is dropped with its rows
	if (const TSharedPtr<FEntityMetaDataOutlinerMirror> Existing = FindMirror(InWorld))
	{
		if (Existing->GetTree() == &InTree)
		{
			return;
		}
		Mirrors.Remove(Existing);
		Existing->Detach(/*bRemoveRows=*/ true);
	}

	const TSharedPtr<FEntityMetaDataOutlinerMirror> Mirror = MakeShared<FEntityMetaDataOutlinerMirror>(*Storage, MetaDataTable, InWorld, InTree);
	Mirrors.Add(Mirror);

	// The outliner needs the tree built, and may be the first to ask: the build broadcasts OnRebuilt to the mirror. A tree created with its
	// world is built on an empty store and its nodes arrive with the OnRebuilt that follows the store's scan
	if (UEntityWorldMetaDataResolvedTree* TreeSubsystem = UEntityWorldMetaDataResolvedTree::Get(InWorld))
	{
		TreeSubsystem->BuildTreeIfNeeded();
	}

	// A listener of that build may have removed the tree, and the mirror with it: the two calls below then do nothing
	Mirror->QueueExistingNodes();

	// The entities already loaded have their rows, and the observer of new rows will not report them
	SeedLoadedEntityRows(*Mirror);
}

void UEntityMetaDataOutlinerFactory::StartMirrorsForExistingWorlds()
{
	check(IsInGameThread());
	TArray<UWorld*> Worlds;
	for (TObjectIterator<UWorld> It; It; ++It)
	{
		Worlds.Add(*It);
	}

	for (UWorld* World : Worlds)
	{
		UEntityWorldMetaDataResolvedTree* TreeSubsystem = IsValid(World) ? UEntityWorldMetaDataResolvedTree::Get(World) : nullptr;
		if (TreeSubsystem == nullptr || !TreeSubsystem->HasTree() || FindMirror(World).IsValid())
		{
			continue;
		}
		if (UE::EntityMetaData::Read::FResolvedEntityTree* Tree = TreeSubsystem->GetTree())
		{
			StartMirror(World, *Tree);
		}
	}
}

void UEntityMetaDataOutlinerFactory::StopAllMirrors(bool bRemoveRows)
{
	const TArray<TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>> MirrorsToStop = MoveTemp(Mirrors);
	Mirrors.Reset();
	for (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>& Mirror : MirrorsToStop)
	{
		Mirror->Detach(bRemoveRows);
	}
}

void UEntityMetaDataOutlinerFactory::SeedLoadedEntityRows(UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror& InMirror)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const UWorld* World = InMirror.GetWorld();
	if (Storage == nullptr || World == nullptr || AllEntitiesQuery == InvalidQueryHandle)
	{
		return;
	}

	// Collected first: linking changes rows, which is not done while the query runs
	TArray<RowHandle> EntityRows;
	TArray<TWeakObjectPtr<UObject>> Entities;
	Storage->RunQuery(AllEntitiesQuery, CreateDirectQueryCallbackBinding(
		[&EntityRows, &Entities](IDirectQueryContext& Context, const FTypedElementUObjectColumn* Objects)
		{
			const TConstArrayView<RowHandle> Rows = Context.GetRowHandles();
			EntityRows.Append(Rows.GetData(), Rows.Num());
			const TConstArrayView<const FTypedElementUObjectColumn> ObjectsView(Objects, Context.GetRowCount());
			for (const FTypedElementUObjectColumn& Object : ObjectsView)
			{
				Entities.Add(Object.Object);
			}
		}));

	for (int32 Index = 0; Index < EntityRows.Num() && Index < Entities.Num(); ++Index)
	{
		const UObject* Entity = Entities[Index].Get();
		if (Entity != nullptr && Entity->GetWorld() == World)
		{
			InMirror.OnEntityRowAdded(EntityRows[Index], FSoftObjectPath(Entity));
		}
	}
}

TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror> UEntityMetaDataOutlinerFactory::FindMirror(const UWorld* InWorld) const
{
	if (InWorld == nullptr)
	{
		return nullptr;
	}
	for (const TSharedPtr<UE::EntityEditor::MetaDataOutliner::FEntityMetaDataOutlinerMirror>& Mirror : Mirrors)
	{
		if (Mirror->GetWorld() == InWorld)
		{
			return Mirror;
		}
	}
	return nullptr;
}
