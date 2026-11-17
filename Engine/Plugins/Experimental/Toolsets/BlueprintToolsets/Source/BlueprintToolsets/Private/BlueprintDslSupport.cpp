// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslSupport.h"

#include "Algo/AnyOf.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "UObject/Class.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"

namespace UE::BlueprintDsl
{
	namespace
	{
		struct FServedClass
		{
			const TCHAR* PackageName;
			const TCHAR* ClassName;
			const TCHAR* DisplayName;
			bool bWithSubclasses;
		};

		// Looked up by path, so this module takes no dependency on the modules that define them.
		constexpr FServedClass ServedSubclasses[] =
		{
			{ TEXT("/Script/Blutility"), TEXT("EditorUtilityBlueprint"), TEXT("Editor Utility Blueprint"), /*bWithSubclasses*/ true },
			{ TEXT("/Script/GameplayAbilities"), TEXT("GameplayAbilityBlueprint"), TEXT("Gameplay Ability Blueprint"), /*bWithSubclasses*/ false },
			{ TEXT("/Script/InterchangeEngine"), TEXT("InterchangeBlueprintPipelineBase"), TEXT("Interchange Blueprint Pipeline"), /*bWithSubclasses*/ false },
			{ TEXT("/Script/ActorModifierCoreBlueprint"), TEXT("ActorModifierCoreBlueprint"), TEXT("Actor Modifier Blueprint"), /*bWithSubclasses*/ false },
			{ TEXT("/Script/SceneStateBlueprint"), TEXT("SceneStateTaskBlueprint"), TEXT("Scene State Task Blueprint"), /*bWithSubclasses*/ false },
			// Only its K2 graphs are served: the animation graph has a schema of its own, and the animation dialect reads it.
			{ TEXT("/Script/Engine"), TEXT("AnimBlueprint"), TEXT("Animation Blueprint"), /*bWithSubclasses*/ false },
		};

		struct FServedSchema
		{
			const TCHAR* PackageName;
			const TCHAR* ClassName;
		};

		// K2 schema subclasses that served Blueprint classes give their pages; matched exactly.
		constexpr FServedSchema ServedSubclassSchemas[] =
		{
			{ TEXT("/Script/GameplayAbilitiesEditor"), TEXT("GameplayAbilityGraphSchema") },
		};

		// Compared by address only, never dereferenced.
		const ULevel* OpenLevelOverride = nullptr;

		UClass* Resolve(const FServedClass& Served)
		{
			return FindObject<UClass>(FTopLevelAssetPath(Served.PackageName, Served.ClassName));
		}

		UClass* Resolve(const FServedSchema& Served)
		{
			return FindObject<UClass>(FTopLevelAssetPath(Served.PackageName, Served.ClassName));
		}

		void AppendGraphs(TArray<UEdGraph*>& OutGraphs, const TArray<TObjectPtr<UEdGraph>>& Graphs)
		{
			for (UEdGraph* Graph : Graphs)
			{
				if (Graph)
				{
					OutGraphs.Add(Graph);
				}
			}
		}
	}

	bool IsServedBlueprintClass(const UClass* BlueprintClass)
	{
		if (!BlueprintClass)
		{
			return false;
		}
		if (BlueprintClass == UBlueprint::StaticClass() || BlueprintClass == ULevelScriptBlueprint::StaticClass())
		{
			return true;
		}
		for (const FServedClass& Served : ServedSubclasses)
		{
			const UClass* Root = Resolve(Served);
			if (Root && (Served.bWithSubclasses ? BlueprintClass->IsChildOf(Root) : BlueprintClass == Root))
			{
				return true;
			}
		}
		return false;
	}

	TArray<UClass*> GetServedBlueprintClasses()
	{
		TArray<UClass*> Classes = { UBlueprint::StaticClass(), ULevelScriptBlueprint::StaticClass() };
		for (const FServedClass& Served : ServedSubclasses)
		{
			if (UClass* Root = Resolve(Served))
			{
				Classes.Add(Root);
			}
		}
		return Classes;
	}

	TArray<FString> GetServedBlueprintClassDisplayNames()
	{
		TArray<FString> Names = { TEXT("Level Blueprint") };
		for (const FServedClass& Served : ServedSubclasses)
		{
			if (Resolve(Served))
			{
				Names.Add(Served.DisplayName);
			}
		}
		Names.Sort();
		Names.Insert(TEXT("Blueprint"), 0);
		return Names;
	}

	TArray<UEdGraph*> GetTopLevelGraphs(const UBlueprint& Blueprint)
	{
		TArray<UEdGraph*> Graphs;
		AppendGraphs(Graphs, Blueprint.UbergraphPages);
		AppendGraphs(Graphs, Blueprint.FunctionGraphs);
		for (const FBPInterfaceDescription& Interface : Blueprint.ImplementedInterfaces)
		{
			AppendGraphs(Graphs, Interface.Graphs);
		}
		return Graphs;
	}

	bool IsServedGraph(const UBlueprint& Blueprint, const UEdGraph& Graph)
	{
		const UClass* Schema = Graph.Schema.Get();
		const bool bServedSchema = Schema && (Schema == UEdGraphSchema_K2::StaticClass()
			|| Algo::AnyOf(ServedSubclassSchemas, [Schema](const FServedSchema& Served) { return Schema == Resolve(Served); }));
		return bServedSchema && GetTopLevelGraphs(Blueprint).Contains(&Graph);
	}

	bool IsLevelOpenInEditor(const ULevel* Level)
	{
		if (!Level)
		{
			return false;
		}
		if (Level == OpenLevelOverride)
		{
			return true;
		}
		const UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			return false;
		}
		if (Level == EditorWorld->PersistentLevel)
		{
			return true;
		}
		for (const ULevelStreaming* StreamingLevel : EditorWorld->GetStreamingLevels())
		{
			if (StreamingLevel && StreamingLevel->GetLoadedLevel() == Level)
			{
				return true;
			}
		}
		return false;
	}

	namespace Private
	{
		FScopedOpenLevelOverride::FScopedOpenLevelOverride(const ULevel* Level)
			: PreviousLevel(OpenLevelOverride)
		{
			OpenLevelOverride = Level;
		}

		FScopedOpenLevelOverride::~FScopedOpenLevelOverride()
		{
			OpenLevelOverride = PreviousLevel;
		}
	}
}
