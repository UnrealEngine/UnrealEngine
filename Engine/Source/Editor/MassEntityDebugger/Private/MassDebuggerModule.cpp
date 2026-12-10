// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/ProcessingTypes.h"
#include "IMassDebuggerModule.h"
#include "Features/IModularFeatures.h"

#if WITH_MASSENTITY_DEBUG

#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#include "SMassDebugger.h"
#include "MassDebuggerModel.h"
#include "MassDebuggerStyle.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "Mass"

static const FName MassDebugTabName("MassDebugger");

class FMassDebuggerModule : public IMassDebuggerModule, public IModularFeature
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override;

	/** IMassDebuggerModule implementation */
	virtual bool OpenDebugger(const FMassEntityManager& EntityManager) override;
	virtual TSharedPtr<const FMassEntityManager> GetDebuggerEntityManager() const override;
	virtual bool GetSavedQueries(TArray<FMassDebuggerSavedQuery>& OutQueries) const override;
	virtual bool SaveQuery(const FMassDebuggerSavedQuery& Query) override;
	virtual bool RemoveSavedQuery(const FString& Name) override;

private:
	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& SpawnTabArgs);

	/** The nomad tab's debugger, while the tab is open */
	TWeakPtr<SMassDebugger> DebuggerWidget;
};

IMPLEMENT_MODULE(FMassDebuggerModule, MassEntityDebugger)

namespace UE::Mass::Debug::Private
{
	FMassDebuggerSavedQuery MakeSavedQuery(const UE::MassDebugger::FEditableQuery& EditableQuery)
	{
		FMassDebuggerSavedQuery SavedQuery;
		SavedQuery.Name = EditableQuery.Name;
		for (const TSharedPtr<UE::MassDebugger::FFragmentEntry>& Entry : EditableQuery.FragmentRequirements)
		{
			if (Entry.IsValid() && Entry->StructType.IsValid())
			{
				SavedQuery.FragmentRequirements.Add({ Entry->StructType.Get(), Entry->AccessMode, Entry->Presence });
			}
		}
		for (const TSharedPtr<UE::MassDebugger::FFragmentEntry>& Entry : EditableQuery.TagRequirements)
		{
			if (Entry.IsValid() && Entry->StructType.IsValid())
			{
				SavedQuery.TagRequirements.Add({ Entry->StructType.Get(), Entry->AccessMode, Entry->Presence });
			}
		}
		return SavedQuery;
	}

	UE::MassDebugger::FEditableQuery MakeEditableQuery(const FMassDebuggerSavedQuery& SavedQuery)
	{
		UE::MassDebugger::FEditableQuery EditableQuery;
		EditableQuery.Name = SavedQuery.Name;
		for (const FMassDebuggerSavedQuery::FRequirement& Requirement : SavedQuery.FragmentRequirements)
		{
			const TSharedRef<UE::MassDebugger::FFragmentEntry> Entry = MakeShared<UE::MassDebugger::FFragmentEntry>();
			Entry->StructType = Requirement.StructType;
			Entry->AccessMode = Requirement.Access;
			Entry->Presence = Requirement.Presence;
			EditableQuery.FragmentRequirements.Add(Entry);
		}
		for (const FMassDebuggerSavedQuery::FRequirement& Requirement : SavedQuery.TagRequirements)
		{
			const TSharedRef<UE::MassDebugger::FFragmentEntry> Entry = MakeShared<UE::MassDebugger::FFragmentEntry>();
			Entry->StructType = Requirement.StructType;
			Entry->Presence = Requirement.Presence;
			Entry->bShowAccessMode = false;
			EditableQuery.TagRequirements.Add(Entry);
		}
		return EditableQuery;
	}

	FString GetSavedQueryName(const TSharedPtr<FJsonValue>& JsonQuery)
	{
		const TSharedPtr<FJsonObject>* JsonObject = nullptr;
		FString Name;
		if (JsonQuery.IsValid() && JsonQuery->TryGetObject(JsonObject) && JsonObject->IsValid())
		{
			(*JsonObject)->TryGetStringField(TEXT("Name"), Name);
		}
		return Name;
	}
} // UE::Mass::Debug::Private

bool FMassDebuggerModule::OpenDebugger(const FMassEntityManager& EntityManager)
{
	// a commandlet starts no Slate application for the tab's window
	if (!FSlateApplication::IsInitialized() || !SMassDebugger::ListsEntityManager(EntityManager))
	{
		return false;
	}
	FGlobalTabmanager::Get()->TryInvokeTab(MassDebugTabName);
	const TSharedPtr<SMassDebugger> Debugger = DebuggerWidget.Pin();
	return Debugger.IsValid() && Debugger->SelectEnvironment(EntityManager);
}

TSharedPtr<const FMassEntityManager> FMassDebuggerModule::GetDebuggerEntityManager() const
{
	const TSharedPtr<SMassDebugger> Debugger = DebuggerWidget.Pin();
	return Debugger.IsValid() ? Debugger->GetSelectedEntityManager() : nullptr;
}

bool FMassDebuggerModule::GetSavedQueries(TArray<FMassDebuggerSavedQuery>& OutQueries) const
{
	OutQueries.Reset();
	TArray<TSharedPtr<FJsonValue>> JsonQueries;
	if (!UE::MassDebugger::ReadSavedQueriesFile(JsonQueries))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& JsonQuery : JsonQueries)
	{
		const TSharedPtr<FJsonObject>* JsonObject = nullptr;
		UE::MassDebugger::FEditableQuery EditableQuery;
		if (JsonQuery.IsValid() && JsonQuery->TryGetObject(JsonObject) && EditableQuery.DeserializeFromJson(*JsonObject))
		{
			OutQueries.Add(UE::Mass::Debug::Private::MakeSavedQuery(EditableQuery));
		}
	}
	return true;
}

bool FMassDebuggerModule::SaveQuery(const FMassDebuggerSavedQuery& Query)
{
	TArray<TSharedPtr<FJsonValue>> JsonQueries;
	if (!UE::MassDebugger::ReadSavedQueriesFile(JsonQueries))
	{
		return false;
	}
	const UE::MassDebugger::FEditableQuery EditableQuery = UE::Mass::Debug::Private::MakeEditableQuery(Query);
	const TSharedRef<FJsonValue> JsonQuery = MakeShared<FJsonValueObject>(EditableQuery.SerializeToJson());
	// matched as the Query Editor's save matches names, ignoring case
	const int32 Index = JsonQueries.IndexOfByPredicate([&Query](const TSharedPtr<FJsonValue>& Existing)
	{
		return UE::Mass::Debug::Private::GetSavedQueryName(Existing) == Query.Name;
	});
	if (Index != INDEX_NONE)
	{
		JsonQueries[Index] = JsonQuery;
	}
	else
	{
		JsonQueries.Add(JsonQuery);
	}
	if (!UE::MassDebugger::WriteSavedQueriesFile(JsonQueries))
	{
		return false;
	}
	if (const TSharedPtr<SMassDebugger> Debugger = DebuggerWidget.Pin())
	{
		Debugger->GetDebuggerModel().ApplySavedQuery(EditableQuery);
	}
	return true;
}

bool FMassDebuggerModule::RemoveSavedQuery(const FString& Name)
{
	TArray<TSharedPtr<FJsonValue>> JsonQueries;
	if (!UE::MassDebugger::ReadSavedQueriesFile(JsonQueries)
		|| JsonQueries.RemoveAll([&Name](const TSharedPtr<FJsonValue>& Existing) { return UE::Mass::Debug::Private::GetSavedQueryName(Existing) == Name; }) == 0
		|| !UE::MassDebugger::WriteSavedQueriesFile(JsonQueries))
	{
		return false;
	}
	if (const TSharedPtr<SMassDebugger> Debugger = DebuggerWidget.Pin())
	{
		Debugger->GetDebuggerModel().RemoveQuery(Name);
	}
	return true;
}


void FMassDebuggerModule::StartupModule()
{
	// This code will execute after your module is loaded into memory (but after global variables are initialized, of course.)
	FMassDebuggerStyle::Initialize();
	FMassDebuggerCommands::Register();

	// register the UI tab
	IModularFeatures::Get().RegisterModularFeature(MassDebugTabName, this);

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		MassDebugTabName,
		FOnSpawnTab::CreateRaw(this, &FMassDebuggerModule::SpawnTab))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
		.SetDisplayName(NSLOCTEXT("MassDebuggerApp", "TabTitle", "Mass Debugger"))
		.SetTooltipText(NSLOCTEXT("MassDebuggerApp", "TooltipText", "Opens Mass Debugger tool."))
		.SetIcon(FSlateIcon(FMassDebuggerStyle::GetStyleSetName(), "MassDebuggerApp.TabIcon"));
}

TSharedRef<SDockTab> FMassDebuggerModule::SpawnTab(const FSpawnTabArgs& SpawnTabArgs)
{
	const TSharedRef<SDockTab> MajorTab = SNew(SMassDebuggerTab)
		.TabRole(ETabRole::NomadTab);

	TSharedPtr<SWidget> TabContent;

	const TSharedRef<SMassDebugger> Debugger = SNew(SMassDebugger, MajorTab, SpawnTabArgs.GetOwnerWindow());
	DebuggerWidget = Debugger;
	TabContent = Debugger;

	MajorTab->SetContent(TabContent.ToSharedRef());

	return MajorTab;
}

namespace UE::Mass::Debug::Private
{
	FAutoConsoleCommand SummonDebbugerCommand(
		TEXT("mass.debug"),
		TEXT("Summon Mass Debugger UI"),
		FConsoleCommandDelegate::CreateLambda([]() 
		{ 
			FGlobalTabmanager::Get()->TryInvokeTab(MassDebugTabName);
		})
	);

} // UE::Mass::Debug::Private

#else // WITH_MASSENTITY_DEBUG

class FMassDebuggerModule : public IMassDebuggerModule, public IModularFeature
{
};

IMPLEMENT_MODULE(FMassDebuggerModule, MassEntityDebugger)

#endif // WITH_MASSENTITY_DEBUG

#undef LOCTEXT_NAMESPACE
