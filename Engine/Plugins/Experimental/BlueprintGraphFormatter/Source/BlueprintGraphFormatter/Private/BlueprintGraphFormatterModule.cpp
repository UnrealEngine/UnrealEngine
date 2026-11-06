// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterModule.h"

#include "BlueprintEditorModule.h"
#include "BlueprintGraphFormatterCommands.h"
#include "BlueprintGraphFormatterLog.h"
#include "BlueprintGraphFormatterSettings.h"
#include "Editor/ActiveGraphResolver.h"
#include "Editor/FormatterKeyTrace.h"
#include "Framework/Application/SlateApplication.h"
#include "Editor/GraphFormatterApplier.h"
#include "Editor/SlateGraphGeometryProvider.h"
#include "Framework/Commands/UICommandList.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Layout/GraphFormatterCore.h"
#include "Layout/GraphSnapshotBuilder.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "GraphEditor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogBlueprintGraphFormatter);

#define LOCTEXT_NAMESPACE "BlueprintGraphFormatter"

void FBlueprintGraphFormatterModule::StartupModule()
{
	FBlueprintGraphFormatterCommands::Register();

	// Loading Kismet before the editor engine exists crashes in its startup, so wait for the engine.
	if (GEditor)
	{
		MapCommands();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FBlueprintGraphFormatterModule::MapCommands);
	}
}

void FBlueprintGraphFormatterModule::ShutdownModule()
{
	if (PostEngineInitHandle.IsValid())
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		PostEngineInitHandle.Reset();
	}
	if (KeyTrace.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(KeyTrace);
	}
	KeyTrace.Reset();
	for (IConsoleObject* Cmd : ConsoleCommands)
	{
		IConsoleManager::Get().UnregisterConsoleObject(Cmd);
	}
	ConsoleCommands.Reset();
	if (FBlueprintEditorModule* Kismet = FModuleManager::GetModulePtr<FBlueprintEditorModule>("Kismet"))
	{
		if (FBlueprintGraphFormatterCommands::IsRegistered())
		{
			Kismet->GetsSharedBlueprintEditorCommands()->UnmapAction(FBlueprintGraphFormatterCommands::Get().FormatGraph);
		}
	}
	FBlueprintGraphFormatterCommands::Unregister();
}

void FBlueprintGraphFormatterModule::MapCommands()
{
	if (!GIsEditor)
	{
		return;
	}
	// The shared list is appended into every Blueprint editor's toolkit commands, so one mapping covers them all.
	FBlueprintEditorModule& Kismet = FModuleManager::LoadModuleChecked<FBlueprintEditorModule>("Kismet");
	Kismet.GetsSharedBlueprintEditorCommands()->MapAction(
		FBlueprintGraphFormatterCommands::Get().FormatGraph,
		FExecuteAction::CreateRaw(this, &FBlueprintGraphFormatterModule::ExecuteFormatFromKey),
		FCanExecuteAction::CreateRaw(this, &FBlueprintGraphFormatterModule::CanFormat));

	ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("BlueprintGraphFormatter.Format"),
		TEXT("Formats the focused Blueprint graph, same as pressing the Format Graph key."),
		FConsoleCommandDelegate::CreateRaw(this, &FBlueprintGraphFormatterModule::ExecuteFormat)));
	ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("BlueprintGraphFormatter.Diagnose"),
		TEXT("Logs which Blueprint editor and graph the formatter would act on and why the format key might be ignored."),
		FConsoleCommandDelegate::CreateRaw(this, &FBlueprintGraphFormatterModule::Diagnose)));

	if (FSlateApplication::IsInitialized())
	{
		KeyTrace = MakeShared<FFormatterKeyTrace>(FBlueprintGraphFormatterCommands::Get().FormatGraph,
			FSimpleDelegate::CreateRaw(this, &FBlueprintGraphFormatterModule::ExecuteFormat),
			TDelegate<bool()>::CreateRaw(this, &FBlueprintGraphFormatterModule::CanFormat));
		FSlateApplication::Get().RegisterInputPreProcessor(KeyTrace);
	}

	UE_LOGF(LogBlueprintGraphFormatter, Log, "Blueprint Graph Formatter ready. Press %ls in a Blueprint graph to format.", *FormatKeyName());
}

FKey FBlueprintGraphFormatterModule::FormatKey() const
{
	if (FBlueprintGraphFormatterCommands::IsRegistered())
	{
		const TSharedRef<const FInputChord> Chord = FBlueprintGraphFormatterCommands::Get().FormatGraph->GetActiveChord(EMultipleKeyBindingIndex::Primary);
		if (Chord->Key.IsValid())
		{
			return Chord->Key;
		}
	}
	return EKeys::G;
}

FString FBlueprintGraphFormatterModule::FormatKeyName() const
{
	return FormatKey().GetDisplayName().ToString();
}

void FBlueprintGraphFormatterModule::Diagnose()
{
	FBlueprintEditorModule* Kismet = FModuleManager::GetModulePtr<FBlueprintEditorModule>("Kismet");
	if (!Kismet)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Diagnose: Kismet module is not loaded.");
		return;
	}
	const TSharedRef<FUICommandList> Shared = Kismet->GetsSharedBlueprintEditorCommands();
	const TSharedPtr<FUICommandInfo> Command = FBlueprintGraphFormatterCommands::Get().FormatGraph;
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Diagnose: command mapped on shared list = %ls, active chord = %ls, default chord = %ls",
		Shared->IsActionMapped(Command) ? TEXT("yes") : TEXT("no"),
		*Command->GetActiveChord(EMultipleKeyBindingIndex::Primary)->GetInputText().ToString(),
		*Command->GetDefaultChord(EMultipleKeyBindingIndex::Primary).GetInputText().ToString());

	int32 OpenBlueprints = 0;
	if (GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			for (UObject* Asset : AssetEditors->GetAllEditedAssets())
			{
				UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
				if (!Blueprint)
				{
					continue;
				}
				++OpenBlueprints;
				TArray<UEdGraph*> Graphs;
				Blueprint->GetAllGraphs(Graphs);
				for (UEdGraph* Graph : Graphs)
				{
					const TSharedPtr<SGraphEditor> Widget = SGraphEditor::FindGraphEditorForGraph(Graph);
					if (!Widget.IsValid())
					{
						continue;
					}
					UE_LOGF(LogBlueprintGraphFormatter, Log, "  '%ls' graph '%ls': widget open, focused = %ls, read-only = %ls, selected = %d",
						*Blueprint->GetName(), *Graph->GetName(),
						Widget->HasAnyUserFocusOrFocusedDescendants() ? TEXT("yes") : TEXT("no"),
						FBlueprintEditorUtils::IsGraphReadOnly(Graph) ? TEXT("yes") : TEXT("no"),
						Widget->GetSelectedNodes().Num());
				}
			}
		}
	}
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Diagnose: %d Blueprint asset(s) open in editors, %d registered with the Kismet module.", OpenBlueprints, Kismet->GetBlueprintEditors().Num());
	const FActiveGraphContext Context = FActiveGraphResolver::Resolve();
	FFormatterKeyTrace::LogCommandsUsingChord(*FBlueprintGraphFormatterCommands::Get().FormatGraph->GetActiveChord(EMultipleKeyBindingIndex::Primary));
	UE_LOGF(LogBlueprintGraphFormatter, Log, "Diagnose: resolver picked %ls; CanFormat = %ls%ls%ls",
		Context.IsValid() ? *Context.Graph->GetName() : TEXT("nothing"), CanFormat() ? TEXT("true") : TEXT("false"),
		Context.IsValid() ? TEXT("") : TEXT("; reason: "), *Context.FailureReason);
}

bool FBlueprintGraphFormatterModule::CanFormat() const
{
	const FActiveGraphContext Context = FActiveGraphResolver::Resolve();
	return Context.IsValid() && !FBlueprintEditorUtils::IsGraphReadOnly(Context.Graph);
}

void FBlueprintGraphFormatterModule::ExecuteFormat()
{
	if (KeyTrace.IsValid())
	{
		KeyTrace->NotifyCommandFired();
	}
	const FActiveGraphContext Context = FActiveGraphResolver::Resolve();
	if (!Context.IsValid())
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: nothing to format. %ls. Run BlueprintGraphFormatter.Diagnose for details.", *Context.FailureReason);
		return;
	}
	ExecuteFormatOn(Context);
}

void FBlueprintGraphFormatterModule::ExecuteFormatFromKey()
{
	// A press the tracer did not arm (focus outside a graph panel, with one visible graph) formats on key down through the command list; CanFormat decides.
	if (KeyTrace.IsValid() && KeyTrace->DeferToKeyRelease())
	{
		return;
	}
	ExecuteFormat();
}

void FBlueprintGraphFormatterModule::ExecuteFormatOn(const FActiveGraphContext& Context)
{
	if (FBlueprintEditorUtils::IsGraphReadOnly(Context.Graph))
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: graph '%ls' is read-only, nothing changed.", *Context.Graph->GetName());
		return;
	}

	const UBlueprintGraphFormatterSettings* Settings = GetDefault<UBlueprintGraphFormatterSettings>();
	const FFormatParams Params = FFormatParams::FromSettings(*Settings);
	const bool bDetailed = Settings->bLogSummary;
	const double StartTime = FPlatformTime::Seconds();

	if (!Context.Panel)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: graph '%ls' has no panel widget; node sizes are measured off screen.", *Context.Graph->GetName());
	}

	FSlateGraphGeometryProvider Geometry(Context.Panel);
	FGraphSnapshot Snapshot;
	FGraphSnapshotBuilder::Build(Context.Graph, Context.Selection, Geometry, Snapshot);

	int32 Counts[6] = { 0, 0, 0, 0, 0, 0 };
	int32 Selected = 0;
	int32 Heuristic = 0;
	for (const FFormatNode& Node : Snapshot.Nodes)
	{
		++Counts[static_cast<int32>(Node.Kind)];
		Selected += Node.bSelected ? 1 : 0;
		Heuristic += Node.bUsedHeuristicGeometry ? 1 : 0;
	}
	const FString Scope = Snapshot.bSelectionScope ? FString::Printf(TEXT("%d selected, formatting their execution paths"), Selected) : FString(TEXT("whole graph"));
	UE_LOGF(LogBlueprintGraphFormatter, Log,
		"Format Graph: '%ls' (%ls), %ls inputs, grid %d, exec gap %d, input gap %d, stack gap %d. %d nodes: %d event, %d exec, %d pure, %d reroute, %d comment, %d other.",
		*Context.Graph->GetName(), *Scope,
		Params.bStackedInputs ? TEXT("stacked") : TEXT("expanded"),
		Settings->GridSize, Settings->ExecGapX, Settings->InputGapX, Settings->StackGapY,
		Snapshot.Nodes.Num(), Counts[0], Counts[1], Counts[2], Counts[3], Counts[4], Counts[5]);

	if (Snapshot.Nodes.IsEmpty())
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: the graph is empty.");
		return;
	}

	FLayoutResult Result;
	FGraphFormatterCore::Format(Snapshot, Params, Result);

	if (Result.NumBlocks == 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: no execution block contains the selection, so nothing was laid out. Select a node on the path you want formatted, or clear the selection to format everything.");
	}
	for (const FString& Line : Result.BlockSummaries)
	{
		if (bDetailed)
		{
			UE_LOGF(LogBlueprintGraphFormatter, Log, "  %ls", *Line);
		}
		else
		{
			UE_LOGF(LogBlueprintGraphFormatter, Verbose, "  %ls", *Line);
		}
	}
	for (const FString& Info : Result.Infos)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "  %ls", *Info);
	}
	for (const FString& Note : Result.Notes)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "  %ls", *Note);
	}

	const int32 Changed = FGraphFormatterApplier::Apply(Context, Snapshot, Result);
	int32 Computed = Result.NewPositions.Num() + Result.NewCommentBounds.Num() + Result.CommentsToShowBubble.Num();
	for (const FNewReroute& Reroute : Result.NewReroutes)
	{
		Computed += Reroute.Knots.Num();
	}
	Computed += Result.NewMergeKnots.Num();
	Computed += Result.NumAppliedGetters();
	Computed += Result.KnotsToRemove.Num();
	const double ElapsedMs = (FPlatformTime::Seconds() - StartTime) * 1000.0;

	if (Result.IsEmpty())
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Format Graph: %d block(s) checked, already formatted, nothing changed (%.1f ms).", Result.NumBlocks, ElapsedMs);
	}
	else
	{
		UE_LOGF(LogBlueprintGraphFormatter, Log, "Format Graph: %d block(s), %d node position(s), %d comment box(es), %d bubble(s), %d wire(s) rerouted, %d reroute(s) removed, %d Get(s) added in %.1f ms.",
			Result.NumBlocks, Result.NewPositions.Num(), Result.NewCommentBounds.Num(), Result.CommentsToShowBubble.Num(), Result.NewReroutes.Num(), Result.KnotsToRemove.Num(), Result.NumAppliedGetters(), ElapsedMs);
	}
	if (Changed != Computed)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: computed %d change(s) but applied %d; some nodes went away between snapshot and apply.", Computed, Changed);
	}
	if (Heuristic > 0)
	{
		UE_LOGF(LogBlueprintGraphFormatter, Warning, "Format Graph: %d node(s) used estimated sizes or pin positions. Wires on those nodes may not be perfectly straight.",
			Heuristic);
		for (const FFormatNode& Node : Snapshot.Nodes)
		{
			if (!Node.bUsedHeuristicGeometry)
			{
				continue;
			}
			if (bDetailed)
			{
				UE_LOGF(LogBlueprintGraphFormatter, Log, "  estimated geometry: '%ls'", *Node.DebugTitle);
			}
			else
			{
				UE_LOGF(LogBlueprintGraphFormatter, Verbose, "  estimated geometry: '%ls'", *Node.DebugTitle);
			}
		}
	}
	if (bDetailed)
	{
		for (const TPair<int32, FVector2f>& Entry : Result.NewPositions)
		{
			const FFormatNode& Node = Snapshot.Nodes[Entry.Key];
			UE_LOGF(LogBlueprintGraphFormatter, Log, "  moved '%ls' (%.0f, %.0f) -> (%.0f, %.0f)", *Node.DebugTitle, Node.Pos.X, Node.Pos.Y, Entry.Value.X, Entry.Value.Y);
		}
		for (const TPair<int32, FSlateRect>& Entry : Result.NewCommentBounds)
		{
			const FFormatNode& Node = Snapshot.Nodes[Entry.Key];
			UE_LOGF(LogBlueprintGraphFormatter, Log, "  comment '%ls' -> (%.0f, %.0f) size (%.0f x %.0f)", *Node.DebugTitle, Entry.Value.Left, Entry.Value.Top, Entry.Value.GetSize().X, Entry.Value.GetSize().Y);
		}
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FBlueprintGraphFormatterModule, BlueprintGraphFormatter)
