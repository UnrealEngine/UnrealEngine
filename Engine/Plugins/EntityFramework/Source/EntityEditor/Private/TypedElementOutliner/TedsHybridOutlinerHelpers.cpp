// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsHybridOutlinerHelpers.h"

#include "ActorCompatibility/TEDSActorOutlinerItem.h"
#include "ActorFolders/ActorFolderColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Entity.h"
#include "EntityProxyActor.h"
#include "LevelEditor.h"
#include "LevelEntity.h"
#include "TedsAlertColumns.h"
#include "TedsOutlinerItem.h"
#include "TedsOutliner/Public/TedsOutlinerHelpers.h"

#define LOCTEXT_NAMESPACE "TedsHybridOutlinerHelpers"

namespace TEDSOutliner::Helpers
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Outliner;
	
	FSceneOutlinerTreeItemID TEDSOutlinerDealiaser(RowHandle RowHandle)
	{
		if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if(const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(RowHandle))
			{
				// The hybrid mode TEDS-Outliner still uses the proxies as the IDs for entities (instead of the row handle) for backwards compatibility with FActorMode
				if(const verse::entity* Entity = Cast<verse::entity>(ObjectColumn->Object.Get()))
				{
					if(UE::SceneGraph::AreEntityProxyActorsEnabled())
					{
						if(Entity->GetWorld())
						{
							if (ALevelEntity* Level = ALevelEntity::GetLevelEntityActor(Entity))
							{
								if(AEntityProxyActor* ProxyActor = Level->GetEntityProxyFromEntity(Entity))
								{
									return ProxyActor;
								}
							}
						}
					}
				}
				// The hybrid mode TEDS-Outliner still uses the actor itself as the ID (instead of the row handle) for backwards compatibility with FActorMode
				else if(const AActor* Actor = Cast<AActor>(ObjectColumn->Object.Get()))
				{
					return Actor;
				}
			}
		
			// The hybrid mode TEDS-Outliner still uses the FFolder itself as the ID (instead of the row handle) for backwards compatibility with FActorMode
			if(const FFolderCompatibilityColumn* FolderCompatibilityColumn = Storage->GetColumn<FFolderCompatibilityColumn>(RowHandle))
			{
				return FolderCompatibilityColumn->Folder;
			}
		}
		
		// Simply return the row handle as a backup
		return RowHandle;
	}

	RowHandle GetRowHandleFromOutlinerItem(const ISceneOutlinerTreeItem& InItem)
	{
		// We want to support both the hybrid mode and generic TEDS-Outliner
		if (const FTEDSActorOutlinerTreeItem* HybridModeItem = InItem.CastTo<FTEDSActorOutlinerTreeItem>())
		{
			return HybridModeItem->GetRowHandle();
		}
		else if(const FTedsOutlinerTreeItem* TedsOutlinerItem = InItem.CastTo<FTedsOutlinerTreeItem>())
		{
			return TedsOutlinerItem->GetRowHandle();
		}

		return InvalidRowHandle;
	}
	
	RowHandle GetSCCRowHandleFromOutlinerItem(const ISceneOutlinerTreeItem& InItem, const ICoreProvider* Storage)
	{
		const RowHandle ObjectRowHandle = GetRowHandleFromOutlinerItem(InItem);

		if(const FTypedElementPackageReference* PackageReferenceColumn = Storage->GetColumn<FTypedElementPackageReference>(ObjectRowHandle))
		{
			return PackageReferenceColumn->Row;
		}

		return InvalidRowHandle;
	}

	void RegisterOutlinerSCCFilters(TSharedRef<ISceneOutliner> InOutliner)
	{
		// Only show the filters if we are populating TEDS with revision control data
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.RevisionControl.AutoPopulateState"));
		
		if(!CVar)
		{
			return;
		}

		if(!CVar->GetBool())
		{
			return;
		}

		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage)
		{
			return;
		}

		// SCC Category
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
		TSharedPtr<FFilterCategory> SCCFilterCategory = LevelEditorModule.GetOutlinerFilterCategory(FLevelEditorOutlinerBuiltInCategories::SourceControl());

		// Add a filter for items that are checked out
		FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered CheckedOutFilterDelegate =
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
		{
			const RowHandle PackageRowHandle = GetSCCRowHandleFromOutlinerItem(InItem, Storage);
			const FSccStateColumn* SccState = Storage->GetColumn<FSccStateColumn>(PackageRowHandle);
			return SccState && SccState->bIsLocked;
		});
		
		TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> CheckedOutFilter =
			MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(SCCFilterCategory, "CheckedOut",
				LOCTEXT("CheckedOutFilterName", "Checked Out"), CheckedOutFilterDelegate);

		CheckedOutFilter->SetToolTipText(LOCTEXT("CheckedOutFilterTooltip", "Only show items that you have checked out or pending for add."));
		
		// Add a filter for items that are not at head revision
		FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered NotAtHeadRevisionFilterDelegate =
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
		{
			const RowHandle PackageRowHandle = GetSCCRowHandleFromOutlinerItem(InItem, Storage);
			const FSccStateColumn* SccState = Storage->GetColumn<FSccStateColumn>(PackageRowHandle);
			return SccState && SccState->bIsNotCurrent;
		});
		
		TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> NotAtHeadRevisionFilter =
			MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(SCCFilterCategory, "NotCurrent",
				LOCTEXT("NotCurrentFilterName", "Not at Head Revision"), NotAtHeadRevisionFilterDelegate);

		NotAtHeadRevisionFilter->SetToolTipText(LOCTEXT("NotCurrentFilterTooltip", "Only show items that have a new revision available."));

		// Add a filter for items that are checked out by others
		FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered CheckedOutByOthersFilterDelegate =
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
		{
			const RowHandle PackageRowHandle = GetSCCRowHandleFromOutlinerItem(InItem, Storage);
			const FSccStateColumn* SccState = Storage->GetColumn<FSccStateColumn>(PackageRowHandle);
			return SccState && SccState->bIsExternallyEdited;
		});
		
		TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> CheckedOutByOthersFilter =
			MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(SCCFilterCategory, "CheckedOutByOther",
				LOCTEXT("CheckedOutByOthersFilterName", "Checked Out by Other"), CheckedOutByOthersFilterDelegate);

		CheckedOutByOthersFilter->SetToolTipText(LOCTEXT("CheckedOutByOthersFilterTooltip", "Only show items that are checked out by someone else."));

		// Add a filter for items that are in conflict
		FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered InConflictFilterDelegate =
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
		{
			const RowHandle PackageRowHandle = GetSCCRowHandleFromOutlinerItem(InItem, Storage);
			const FSccStateColumn* SccState = Storage->GetColumn<FSccStateColumn>(PackageRowHandle);
			return SccState && SccState->Modification == ESCCModification::Conflicted;
		});

		TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> InConflictFilter =
			MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(SCCFilterCategory, "InConflict",
				LOCTEXT("InConflictFilterName", "In Conflict"), InConflictFilterDelegate);

		InConflictFilter->SetToolTipText(LOCTEXT("InConflictFilterTooltip", "Only show items that are in conflict."));

		// Add a filter for items that have merged changes
		FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered IsMergedFilterDelegate =
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
		{
			const RowHandle PackageRowHandle = GetSCCRowHandleFromOutlinerItem(InItem, Storage);
			const FSccStateColumn* SccState = Storage->GetColumn<FSccStateColumn>(PackageRowHandle);
			return SccState && SccState->bIsMerged;
		});

		TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> IsMergedFilter =
			MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(SCCFilterCategory, "IsMerged",
				LOCTEXT("IsMergedFilterName", "Is Merged"), IsMergedFilterDelegate);

		IsMergedFilter->SetToolTipText(LOCTEXT("IsMergedFilterTooltip", "Only show items that have merged changes."));
		
		InOutliner->AddFilterToFilterBar(CheckedOutFilter.ToSharedRef());
		InOutliner->AddFilterToFilterBar(NotAtHeadRevisionFilter.ToSharedRef());
		InOutliner->AddFilterToFilterBar(CheckedOutByOthersFilter.ToSharedRef());
		InOutliner->AddFilterToFilterBar(InConflictFilter.ToSharedRef());
		InOutliner->AddFilterToFilterBar(IsMergedFilter.ToSharedRef());
	}
	
	// Don't hardcode more filters here unless absolutely necessary in the short term. The hybrid mode will eventually be deprecated and
	// you should register filters with the full TEDS Outliner instead.
	void RegisterOutlinerFilters(TSharedRef<ISceneOutliner> InOutliner)
	{
		if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			// Alert Category
			TSharedPtr<FFilterCategory> AlertFilterCategory = MakeShared<FFilterCategory>(LOCTEXT("AlertFilterCategory", "Alerts"),
				LOCTEXT("AlertFilterCategoryTooltip", "Filters for items in the Outliner that have any alerts (warning or errors)"));

			// Add a filter for warning alert
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered AlertWarningFilterDelegate =
				FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
			{
				const RowHandle ItemRowHandle = GetRowHandleFromOutlinerItem(InItem);
			
				// Check if this row has the alert column, and if it's a warning
				if(const FTedsAlertColumn* AlertColumn = Storage->GetColumn<FTedsAlertColumn>(ItemRowHandle))
				{
					return AlertColumn->AlertType == FTedsAlertColumnType::Warning;
				}
				return false;

			});
			const TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> WarningFilter =
				MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(AlertFilterCategory, "Warning",
					LOCTEXT("WarningFilterName", "Warning"), AlertWarningFilterDelegate);
		
			WarningFilter->SetToolTipText(LOCTEXT("WarningFilterTooltip", "Only show items that have a warning."));
		
			// Add a filter for error alert
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered AlertErrorFilterDelegate =
				FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
			{
				const RowHandle ItemRowHandle = GetRowHandleFromOutlinerItem(InItem);

				// Check if this row has the alert column, and if it's an error
				if(const FTedsAlertColumn* AlertColumn = Storage->GetColumn<FTedsAlertColumn>(ItemRowHandle))
				{
					return AlertColumn->AlertType == FTedsAlertColumnType::Error;
				}
				return false;
			});
			const TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> ErrorFilter =
				MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(AlertFilterCategory, "Error",
					LOCTEXT("ErrorFilterName", "Error"), AlertErrorFilterDelegate);
		
			ErrorFilter->SetToolTipText(LOCTEXT("ErrorFilterTooltip", "Only show items that have an error."));

			// Add a filter for items that have any alert
			FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered AlertFilterDelegate =
				FGenericFilter<const ISceneOutlinerTreeItem&>::FOnItemFiltered::CreateLambda([Storage](const ISceneOutlinerTreeItem& InItem)
			{
				const RowHandle ItemRowHandle = GetRowHandleFromOutlinerItem(InItem);

				// Check if this row has the alert column
				return Storage->HasColumns<FTedsAlertColumn>(ItemRowHandle);
			});
		
			TSharedPtr<FGenericFilter<const ISceneOutlinerTreeItem&>> AlertFilter =
				MakeShared<FGenericFilter<const ISceneOutlinerTreeItem&>>(AlertFilterCategory, "Alert",
					LOCTEXT("AlertFilterName", "Any Alerts"), AlertFilterDelegate);
		
			AlertFilter->SetToolTipText(LOCTEXT("AlertFilterTooltip", "Only show items that have any alerts (warning or error)."));
		
			// Actually add the filters to the Outliner
			InOutliner->AddFilterToFilterBar(WarningFilter.ToSharedRef());
			InOutliner->AddFilterToFilterBar(ErrorFilter.ToSharedRef());
			InOutliner->AddFilterToFilterBar(AlertFilter.ToSharedRef());
		
			RegisterOutlinerSCCFilters(InOutliner);
		}
	}
	
	bool ShowRowHandlesColumn()
	{
		// This isn't used enough to necessitate caching this Console Variable
		if(const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.UI.ShowTedsOutlinerRowHandles")))
		{
			return CVar->GetBool();
		}

		return false;
	}
}

#undef LOCTEXT_NAMESPACE