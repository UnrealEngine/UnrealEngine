// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/EntityLevelViewport.h"

#include "DragAndDrop/Widgets/ViewportDropHandler.h"
#include "DataStorage/Scope/EditorDataScope.h"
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

}

// Temporary solution to trigger the actor-based level editor viewport signals. We would like to grab the actors from teds rows directly, but due to
// the current deferred row creation, we cannot yet make use of them. Instead, we listen to created actors for now.
class FLevelViewportDropHandler : public FViewportDropHandler
{
public:
	using FViewportDropHandler::FViewportDropHandler;
	
protected:
	virtual int32 ExecuteDrop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::FRowHandleArrayView Input) override
	{
		using namespace UE::Editor::DataStorage;
		
		TArray<AActor*> CreatedActors;		
		FDelegateHandle DelegateHandle = GEditor->OnLevelActorAdded().AddLambda([&CreatedActors](AActor* Actor)
		{
			if (IsValid(Actor))
			{
				CreatedActors.Add(Actor);
			}
		});
		
		int32 Result = FViewportDropHandler::ExecuteDrop(Storage, DropSystem, Input);		
		GEditor->OnLevelActorAdded().Remove(DelegateHandle);
		
		if (!CreatedActors.IsEmpty())
		{
			TArray<UObject*> DroppedObjects;
			for (RowHandle InputRow : Input)
			{
				if (UObject* Object = EntityLevelViewport_Private::GetSourceObjectFromInputRow(Storage, InputRow))
				{
					DroppedObjects.Add(Object);
				}
			}
			
			if (!DroppedObjects.IsEmpty())
			{
				FEditorDelegates::OnNewActorsDropped.Broadcast(DroppedObjects, CreatedActors);
			}
		}
		return Result;
	}
	
	virtual bool ExecuteDropSingle(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::RowHandle InputRow) override
	{
		using namespace UE::Editor::DataStorage;
		
		TArray<AActor*> CreatedActors;		
		FDelegateHandle DelegateHandle = GEditor->OnLevelActorAdded().AddLambda([&CreatedActors](AActor* Actor)
		{
			if (IsValid(Actor))
			{
				CreatedActors.Add(Actor);
			}
		});
		
		bool bResult = FViewportDropHandler::ExecuteDropSingle(Storage, DropSystem, InputRow);		
		GEditor->OnLevelActorAdded().Remove(DelegateHandle);
		
		if (!CreatedActors.IsEmpty())
		{
			if (UObject* Object = EntityLevelViewport_Private::GetSourceObjectFromInputRow(Storage, InputRow))
			{
				FEditorDelegates::OnNewActorsPlaced.Broadcast(Object, CreatedActors);
			}
		}
		return bResult;
	}
	
	virtual bool ExecutePreviewDropSingle(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::RowHandle InputRow) override
	{
		using namespace UE::Editor::DataStorage;
		
		TArray<AActor*> CreatedActors;		
		FDelegateHandle DelegateHandle = GEditor->OnLevelActorAdded().AddLambda([&CreatedActors](AActor* Actor)
		{
			if (IsValid(Actor))
			{
				CreatedActors.Add(Actor);
			}
		});
		
		bool bResult = FViewportDropHandler::ExecutePreviewDropSingle(Storage, DropSystem, InputRow);		
		GEditor->OnLevelActorAdded().Remove(DelegateHandle);
		
		if (!CreatedActors.IsEmpty())
		{
			if (UObject* Object = EntityLevelViewport_Private::GetSourceObjectFromInputRow(Storage, InputRow))
			{
				FEditorDelegates::OnNewActorsPlaced.Broadcast(Object, CreatedActors);
			}
		}
		return bResult;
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
