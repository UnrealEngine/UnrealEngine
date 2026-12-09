// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/EntityLevelViewport.h"

#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/Widgets/ViewportDropHandler.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Elements/Actor/ActorElementData.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "LevelViewportActions.h"
#include "LevelViewportLayoutEntity.h"
#include "Modules/ModuleManager.h"
#include "Operations/DragAndDrop/CVars.h"
#include "SLevelViewport.h"
#include "ViewportTypeDefinition.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "Entity.h" // Needed for the compatibility provider.
#include "TedsAssetDataColumns.h"
#include "TedsOperationInput.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"

namespace UE::Editor
{

namespace EntityLevelViewport_Private
{
	
static DataStorage::RowHandle GetDragAndDropTarget(const FEditorViewportClient& ViewportClient)
{
	using namespace UE::Editor::DataStorage;
	
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (!Compatibility)
	{
		return InvalidRowHandle;
	}
	
	// First we check if the prefab in-place mode is active
	if (const FEditorModeTools* ModeTools = ViewportClient.GetModeTools())
	{
		if (const UEntityPrefabEditorMode* Mode = Cast<UEntityPrefabEditorMode>(ModeTools->GetActiveScriptableMode(UEntityPrefabEditorMode::EM_EntityPrefabEditorModeId)))
		{
			if (const verse::entity* CurrentEntity = Mode->GetCurrentArchetype())
			{
				return Compatibility->FindRowWithCompatibleObjectExplicit(CurrentEntity);
			}
		}
	}

	// Then, we return the current level.
	if (const UWorld* World = ViewportClient.GetWorld())
	{
		if (const ULevel* Level = World->GetCurrentLevel())
		{
			return Compatibility->FindRowWithCompatibleObjectExplicit(Level);
		}
	}

	return InvalidRowHandle;
}

static UObject* GetSourceObjectFromInputRow(const DataStorage::ICoreProvider& Storage, DataStorage::RowHandle InputRow)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Operations;
	
	if (const FSourceColumn* SourceColumn = Storage.GetColumn<FSourceColumn>(InputRow))
	{
		if (const FTypedElementUObjectColumn* Column = Storage.GetColumn<FTypedElementUObjectColumn>(SourceColumn->Value))
		{
			if (UObject* Object = Column->Object.Get(); IsValid(Object))
			{
				return Object;
			}
		}
		if (const FAssetDataColumn_Experimental* Column = Storage.GetColumn<FAssetDataColumn_Experimental>(SourceColumn->Value))
		{
			if (UObject* Asset = Column->AssetData.GetAsset(); IsValid(Asset))
			{
				return Asset;
			}
		}
	}
	return nullptr;
}

TArray<AActor*> GetActorsFromDropResult(const DataStorage::ICoreProvider& Storage, DataStorage::RowHandle InputRow)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Operations;

	TArray<AActor*> Actors;
	if (const FDropTypedElementResultColumn* Column = Storage.GetColumn<FDropTypedElementResultColumn>(InputRow))
	{
		for (const FTypedElementHandle& Element : Column->Elements)
		{
			if (AActor* Actor = ActorElementDataUtil::GetActorFromHandle(Element, /*bSilent*/ true))
			{
				Actors.Add(Actor);
			}
		}
	}
	return Actors;
}
}

// Triggers the legacy actor-based level editor viewport signals.
class FLevelViewportDropHandler : public FViewportDropHandler
{
public:
	using FViewportDropHandler::FViewportDropHandler;
	
protected:
	virtual int32 ExecuteDrop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::FRowHandleArrayView Input) override
	{
		using namespace UE::Editor::DataStorage;

		int32 Result = FViewportDropHandler::ExecuteDrop(Storage, DropSystem, Input);

		TArray<AActor*> CombinedActors;
		TArray<UObject*> DroppedObjects;
		for (RowHandle InputRow : Input)
		{
			TArray<AActor*> RowActors = EntityLevelViewport_Private::GetActorsFromDropResult(Storage, InputRow);
			if (RowActors.IsEmpty())
			{
				continue;
			}
			if (UObject* Object = EntityLevelViewport_Private::GetSourceObjectFromInputRow(Storage, InputRow))
			{
				DroppedObjects.Add(Object);
				if (!RowActors.IsEmpty())
				{
					FEditorDelegates::OnNewActorsPlaced.Broadcast(Object, RowActors);
				}
			}
			
			CombinedActors.Append(RowActors);
		}

		if (!CombinedActors.IsEmpty() && !DroppedObjects.IsEmpty())
		{
			FEditorDelegates::OnNewActorsDropped.Broadcast(DroppedObjects, CombinedActors);
		}
		return Result;
	}
	
	virtual int32 ExecutePreviewDrop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::FRowHandleArrayView Input) override
	{
		using namespace UE::Editor::DataStorage;
		
		int32 Result = FViewportDropHandler::ExecutePreviewDrop(Storage, DropSystem, Input);
		
		for (RowHandle InputRow : Input)
		{
			TArray<AActor*> RowActors = EntityLevelViewport_Private::GetActorsFromDropResult(Storage, InputRow);
			if (RowActors.IsEmpty())
			{
				continue;
			}
			
			if (UObject* Object = EntityLevelViewport_Private::GetSourceObjectFromInputRow(Storage, InputRow))
			{
				FEditorDelegates::OnNewActorsPlaced.Broadcast(Object, RowActors);
			}
		}
		return Result;
	}
};
	
SEntityLevelViewport::SEntityLevelViewport()
{
}

SEntityLevelViewport::~SEntityLevelViewport()
{
	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (Storage->IsRowAvailable(ScopeRow))
		{
			Storage->RemoveScopeRow(ScopeRow);
		}
		ScopeRow = InvalidRowHandle;
	}
}

void SEntityLevelViewport::Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InConstructionArgs)
{
	SLevelViewport::Construct(SLevelViewport::FArguments()
		.ParentLevelEditor(InArgs._ParentLevelEditor)
		.LevelEditorViewportClient(InArgs._LevelEditorViewportClient),
		InConstructionArgs
	);

	DropHandler = MakeUnique<FLevelViewportDropHandler>(GetViewportClient(), EntityLevelViewport_Private::GetDragAndDropTarget);

	using namespace UE::Editor::DataStorage;
	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		const FString ScopeRowLabel = InConstructionArgs.ConfigKey.IsNone()
			? TEXT("Level Editor Viewport")
			: FString::Printf(TEXT("Level Editor Viewport (%s)"), *InConstructionArgs.ConfigKey.ToString());
		ScopeRow = Storage->AddScopeRow(*ScopeRowLabel);
		if (TSharedPtr<ILevelEditor> LevelEditor = GetParentLevelEditor().Pin())
		{
			Storage->SetParentScope(ScopeRow, LevelEditor->GetEditingScopeRow());
		}

		// Cache this viewport's scope on the widget so input-triggered code (e.g. selection) can read it back
		AddMetadata(MakeWidgetScopeMetaData(ScopeRow));
	}
}

void SEntityLevelViewport::RegisterViewportType()
{
	FViewportTypeDefinition Definition(
		[](const FAssetEditorViewportConstructionArgs& ConstructionArgs, TSharedPtr<ILevelEditor> InLevelEditor)
		{
			// Whenever a level viewport creation is requested, we create our own derived type.	
			TSharedPtr<SLevelViewport> EditorViewport = SNew(SEntityLevelViewport, ConstructionArgs)
				.ParentLevelEditor(MoveTemp(InLevelEditor));

			return MakeShareable(new FLevelViewportLayoutEntity(EditorViewport));
		},
		FLevelViewportCommands::Get().SetDefaultViewportType
	);

	// We overwrite the default viewport type with our own.
	FLevelEditorModule& LevelEditorModule = FModuleManager::Get().LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditorModule.RegisterViewportType("Default", MoveTemp(Definition));
}

void SEntityLevelViewport::OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);

	if (DataStorage::Operations::UseDropOperations() && DropHandler->OnDragEnter(Geometry, InputEvent))
	{
		return;
	}
	
	SLevelViewport::OnDragEnter(Geometry, InputEvent);
}

FReply SEntityLevelViewport::OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);

	if (FReply Reply = DropHandler->OnDragOver(Geometry, InputEvent); Reply.IsEventHandled())
	{
		return Reply;
	}
	
	return SLevelViewport::OnDragOver(Geometry, InputEvent);
}

void SEntityLevelViewport::OnDragLeave(const FDragDropEvent& InputEvent)
{
	DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);
	if (DropHandler->OnDragLeave(InputEvent))
	{
		return;
	}
	
	SLevelViewport::OnDragLeave(InputEvent);
}

FReply SEntityLevelViewport::OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	DataStorage::Scope::FPushScopeGuard ScopeGuard(ScopeRow);

	if (DataStorage::Operations::UseDropOperations())
	{
		if (FReply Reply = DropHandler->OnDrop(Geometry, InputEvent); Reply.IsEventHandled())
		{
			return Reply;
		}	
	}

	return SLevelViewport::OnDrop(Geometry, InputEvent);
}
	
}
