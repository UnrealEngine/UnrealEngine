// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECADiffCommands.h"

REGISTER_ECA_COMMAND(FECACommand_DiffWidgetBlueprint);
#include "DiffUtils.h"
#include "GraphDiffControl.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Components/PanelWidget.h"
#include "Editor.h"
#include "EdGraph/EdGraph.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewModelContext.h"

//------------------------------------------------------------------------------
// Load Depot Version
//------------------------------------------------------------------------------

UPackage* FECACommand_DiffWidgetBlueprint::LoadDepotVersion(const FString& PackagePath, int32 Revision)
{
	ISourceControlProvider& SCP = ISourceControlModule::Get().GetProvider();

	FString FileName = SourceControlHelpers::PackageFilename(PackagePath);

	TSharedRef<FUpdateStatus> UpdateOp = ISourceControlOperation::Create<FUpdateStatus>();
	UpdateOp->SetUpdateHistory(true);
	if (SCP.Execute(UpdateOp, FileName) != ECommandResult::Succeeded)
	{
		return nullptr;
	}

	FSourceControlStatePtr State = SCP.GetState(FileName, EStateCacheUsage::Use);
	if (!State.IsValid() || !State->IsSourceControlled())
	{
		return nullptr;
	}

	int32 HistoryIndex = 0;
	if (Revision > 0)
	{
		bool bFound = false;
		for (int32 i = 0; i < State->GetHistorySize(); ++i)
		{
			TSharedPtr<ISourceControlRevision> Rev = State->GetHistoryItem(i);
			if (Rev.IsValid() && FCString::Atoi(*Rev->GetRevision()) == Revision)
			{
				HistoryIndex = i;
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			return nullptr;
		}
	}

	TSharedPtr<ISourceControlRevision> Rev = State->GetHistoryItem(HistoryIndex);
	if (!Rev.IsValid())
	{
		return nullptr;
	}

	return DiffUtils::LoadPackageForDiff(Rev);
}

//------------------------------------------------------------------------------
// Widget Tree Diffing
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_DiffWidgetBlueprint::DiffWidgetTrees(
	UWidgetBlueprint* OldWBP, UWidgetBlueprint* NewWBP)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	TMap<FName, UWidget*> OldWidgets, NewWidgets;
	TMap<FName, FName> OldParents, NewParents;

	if (OldWBP->WidgetTree)
	{
		OldWBP->WidgetTree->ForEachWidget([&](UWidget* Widget) {
			OldWidgets.Add(Widget->GetFName(), Widget);
			UWidget* Parent = Widget->GetParent();
			OldParents.Add(Widget->GetFName(), Parent ? Parent->GetFName() : NAME_None);
		});
	}

	if (NewWBP->WidgetTree)
	{
		NewWBP->WidgetTree->ForEachWidget([&](UWidget* Widget) {
			NewWidgets.Add(Widget->GetFName(), Widget);
			UWidget* Parent = Widget->GetParent();
			NewParents.Add(Widget->GetFName(), Parent ? Parent->GetFName() : NAME_None);
		});
	}

	TArray<TSharedPtr<FJsonValue>> Added, Removed, Reparented, TypeChanged;

	for (auto& [Name, Widget] : NewWidgets)
	{
		if (!OldWidgets.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("class"), Widget->GetClass()->GetName());
			Entry->SetStringField(TEXT("parent"), NewParents[Name].ToString());
			Added.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}

	for (auto& [Name, Widget] : OldWidgets)
	{
		if (!NewWidgets.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("class"), Widget->GetClass()->GetName());
			Entry->SetStringField(TEXT("parent"), OldParents[Name].ToString());
			Removed.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}

	for (auto& [Name, Widget] : NewWidgets)
	{
		if (OldWidgets.Contains(Name))
		{
			if (OldParents[Name] != NewParents[Name])
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Name.ToString());
				Entry->SetStringField(TEXT("old_parent"), OldParents[Name].ToString());
				Entry->SetStringField(TEXT("new_parent"), NewParents[Name].ToString());
				Reparented.Add(MakeShared<FJsonValueObject>(Entry));
			}

			if (OldWidgets[Name]->GetClass() != Widget->GetClass())
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Name.ToString());
				Entry->SetStringField(TEXT("old_class"), OldWidgets[Name]->GetClass()->GetName());
				Entry->SetStringField(TEXT("new_class"), Widget->GetClass()->GetName());
				TypeChanged.Add(MakeShared<FJsonValueObject>(Entry));
			}
		}
	}

	Result->SetArrayField(TEXT("added"), Added);
	Result->SetArrayField(TEXT("removed"), Removed);
	Result->SetArrayField(TEXT("reparented"), Reparented);
	Result->SetArrayField(TEXT("type_changed"), TypeChanged);
	Result->SetNumberField(TEXT("old_widget_count"), OldWidgets.Num());
	Result->SetNumberField(TEXT("new_widget_count"), NewWidgets.Num());

	return Result;
}

//------------------------------------------------------------------------------
// MVVM Binding Diffing
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_DiffWidgetBlueprint::DiffMVVMBindings(
	UWidgetBlueprint* OldWBP, UWidgetBlueprint* NewWBP)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	UMVVMEditorSubsystem* MVVMSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!MVVMSubsystem)
	{
		Result->SetStringField(TEXT("error"), TEXT("MVVM Editor Subsystem not available"));
		return Result;
	}

	UMVVMBlueprintView* OldView = MVVMSubsystem->GetView(OldWBP);
	UMVVMBlueprintView* NewView = MVVMSubsystem->GetView(NewWBP);

	// Diff ViewModel assignments
	TMap<FName, FString> OldVMs, NewVMs;
	if (OldView)
	{
		for (const FMVVMBlueprintViewModelContext& Ctx : OldView->GetViewModels())
		{
			OldVMs.Add(Ctx.GetViewModelName(), Ctx.GetViewModelClass() ? Ctx.GetViewModelClass()->GetName() : TEXT("null"));
		}
	}
	if (NewView)
	{
		for (const FMVVMBlueprintViewModelContext& Ctx : NewView->GetViewModels())
		{
			NewVMs.Add(Ctx.GetViewModelName(), Ctx.GetViewModelClass() ? Ctx.GetViewModelClass()->GetName() : TEXT("null"));
		}
	}

	TArray<TSharedPtr<FJsonValue>> AddedVMs, RemovedVMs;
	for (auto& [Name, Class] : NewVMs)
	{
		if (!OldVMs.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("class"), Class);
			AddedVMs.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}
	for (auto& [Name, Class] : OldVMs)
	{
		if (!NewVMs.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("class"), Class);
			RemovedVMs.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}

	// Diff bindings by display string
	TSet<FString> OldBindingStrs, NewBindingStrs;
	if (OldView)
	{
		for (int32 i = 0; i < OldView->GetNumBindings(); ++i)
		{
			const FMVVMBlueprintViewBinding* Binding = OldView->GetBindingAt(i);
			if (Binding) { OldBindingStrs.Add(Binding->GetDisplayNameString(OldWBP)); }
		}
	}
	if (NewView)
	{
		for (int32 i = 0; i < NewView->GetNumBindings(); ++i)
		{
			const FMVVMBlueprintViewBinding* Binding = NewView->GetBindingAt(i);
			if (Binding) { NewBindingStrs.Add(Binding->GetDisplayNameString(NewWBP)); }
		}
	}

	TArray<TSharedPtr<FJsonValue>> AddedBindings, RemovedBindings;
	for (const FString& Str : NewBindingStrs)
	{
		if (!OldBindingStrs.Contains(Str)) { AddedBindings.Add(MakeShared<FJsonValueString>(Str)); }
	}
	for (const FString& Str : OldBindingStrs)
	{
		if (!NewBindingStrs.Contains(Str)) { RemovedBindings.Add(MakeShared<FJsonValueString>(Str)); }
	}

	Result->SetArrayField(TEXT("added_viewmodels"), AddedVMs);
	Result->SetArrayField(TEXT("removed_viewmodels"), RemovedVMs);
	Result->SetArrayField(TEXT("added_bindings"), AddedBindings);
	Result->SetArrayField(TEXT("removed_bindings"), RemovedBindings);

	return Result;
}

//------------------------------------------------------------------------------
// Graph Diffing
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_DiffWidgetBlueprint::DiffGraphs(
	UWidgetBlueprint* OldWBP, UWidgetBlueprint* NewWBP)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> AllGraphDiffs;

	TMap<FString, UEdGraph*> OldGraphMap;
	for (UEdGraph* Graph : OldWBP->UbergraphPages) { OldGraphMap.Add(Graph->GetName(), Graph); }
	for (UEdGraph* Graph : OldWBP->FunctionGraphs) { OldGraphMap.Add(Graph->GetName(), Graph); }

	auto DiffGraphList = [&](const TArray<TObjectPtr<UEdGraph>>& Graphs, const FString& Category)
	{
		for (UEdGraph* NewGraph : Graphs)
		{
			FString GraphName = NewGraph->GetName();
			UEdGraph** OldGraphPtr = OldGraphMap.Find(GraphName);

			if (!OldGraphPtr)
			{
				TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("graph"), GraphName);
				Entry->SetStringField(TEXT("category"), Category);
				Entry->SetStringField(TEXT("change"), TEXT("added"));
				Entry->SetNumberField(TEXT("node_count"), (double)NewGraph->Nodes.Num());
				AllGraphDiffs.Add(MakeShared<FJsonValueObject>(Entry));
				continue;
			}

			TArray<FDiffSingleResult> Diffs;
			FGraphDiffControl::DiffGraphs(*OldGraphPtr, NewGraph, Diffs);

			if (Diffs.Num() > 0)
			{
				TSharedPtr<FJsonObject> GraphEntry = MakeShared<FJsonObject>();
				GraphEntry->SetStringField(TEXT("graph"), GraphName);
				GraphEntry->SetStringField(TEXT("category"), Category);
				GraphEntry->SetNumberField(TEXT("diff_count"), Diffs.Num());

				TArray<TSharedPtr<FJsonValue>> DiffEntries;
				for (const FDiffSingleResult& Diff : Diffs)
				{
					TSharedPtr<FJsonObject> DiffObj = MakeShared<FJsonObject>();
					DiffObj->SetStringField(TEXT("description"), Diff.DisplayString.ToString());
					DiffEntries.Add(MakeShared<FJsonValueObject>(DiffObj));
				}
				GraphEntry->SetArrayField(TEXT("diffs"), DiffEntries);
				AllGraphDiffs.Add(MakeShared<FJsonValueObject>(GraphEntry));
			}

			OldGraphMap.Remove(GraphName);
		}
	};

	DiffGraphList(NewWBP->UbergraphPages, TEXT("EventGraph"));
	DiffGraphList(NewWBP->FunctionGraphs, TEXT("Function"));

	for (auto& [Name, Graph] : OldGraphMap)
	{
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("graph"), Name);
		Entry->SetStringField(TEXT("change"), TEXT("removed"));
		Entry->SetNumberField(TEXT("node_count"), (double)Graph->Nodes.Num());
		AllGraphDiffs.Add(MakeShared<FJsonValueObject>(Entry));
	}

	Result->SetArrayField(TEXT("graphs"), AllGraphDiffs);
	return Result;
}

//------------------------------------------------------------------------------
// Property Diffing
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_DiffWidgetBlueprint::DiffProperties(
	UWidgetBlueprint* OldWBP, UWidgetBlueprint* NewWBP)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	TArray<FSingleObjectDiffEntry> CDODiffs;
	if (OldWBP->GeneratedClass && NewWBP->GeneratedClass)
	{
		DiffUtils::CompareUnrelatedObjects(
			OldWBP->GeneratedClass->GetDefaultObject(),
			NewWBP->GeneratedClass->GetDefaultObject(),
			CDODiffs);
	}

	TArray<TSharedPtr<FJsonValue>> PropDiffs;
	for (const FSingleObjectDiffEntry& Diff : CDODiffs)
	{
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("property"), Diff.Identifier.ToDisplayName());
		Entry->SetStringField(TEXT("diff_type"),
			Diff.DiffType == EPropertyDiffType::PropertyAddedToA ? TEXT("removed") :
			Diff.DiffType == EPropertyDiffType::PropertyAddedToB ? TEXT("added") :
			TEXT("changed"));
		PropDiffs.Add(MakeShared<FJsonValueObject>(Entry));
	}

	Result->SetArrayField(TEXT("property_diffs"), PropDiffs);
	Result->SetNumberField(TEXT("diff_count"), PropDiffs.Num());

	return Result;
}

//------------------------------------------------------------------------------
// Variable Diffing
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_DiffWidgetBlueprint::DiffVariables(
	UWidgetBlueprint* OldWBP, UWidgetBlueprint* NewWBP)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	TMap<FName, FBPVariableDescription*> OldVars, NewVars;
	for (FBPVariableDescription& Var : OldWBP->NewVariables) { OldVars.Add(Var.VarName, &Var); }
	for (FBPVariableDescription& Var : NewWBP->NewVariables) { NewVars.Add(Var.VarName, &Var); }

	TArray<TSharedPtr<FJsonValue>> Added, Removed, Changed;

	for (auto& [Name, Var] : NewVars)
	{
		if (!OldVars.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("type"), Var->VarType.PinCategory.ToString());
			Added.Add(MakeShared<FJsonValueObject>(Entry));
		}
		else if (OldVars[Name]->VarType != Var->VarType)
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("old_type"), OldVars[Name]->VarType.PinCategory.ToString());
			Entry->SetStringField(TEXT("new_type"), Var->VarType.PinCategory.ToString());
			Changed.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}
	for (auto& [Name, Var] : OldVars)
	{
		if (!NewVars.Contains(Name))
		{
			TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("name"), Name.ToString());
			Entry->SetStringField(TEXT("type"), Var->VarType.PinCategory.ToString());
			Removed.Add(MakeShared<FJsonValueObject>(Entry));
		}
	}

	Result->SetArrayField(TEXT("added"), Added);
	Result->SetArrayField(TEXT("removed"), Removed);
	Result->SetArrayField(TEXT("type_changed"), Changed);

	return Result;
}

//------------------------------------------------------------------------------
// Main Execute
//------------------------------------------------------------------------------

FECACommandResult FECACommand_DiffWidgetBlueprint::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString WidgetPath;
	if (!GetStringParam(Params, TEXT("widget_path"), WidgetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: widget_path"));
	}

	FString CategoriesStr;
	GetStringParam(Params, TEXT("categories"), CategoriesStr, false);
	TSet<FString> Categories;
	if (!CategoriesStr.IsEmpty())
	{
		TArray<FString> Parts;
		CategoriesStr.ParseIntoArray(Parts, TEXT(","));
		for (const FString& Part : Parts) { Categories.Add(Part.TrimStartAndEnd().ToLower()); }
	}
	bool bAllCategories = Categories.Num() == 0;

	int32 Revision = -1;
	GetIntParam(Params, TEXT("revision"), Revision, false);

	UWidgetBlueprint* NewWBP = LoadObject<UWidgetBlueprint>(nullptr, *WidgetPath);
	if (!NewWBP)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("Could not load Widget Blueprint: %s"), *WidgetPath));
	}

	UPackage* OldPackage = LoadDepotVersion(WidgetPath, Revision);
	if (!OldPackage)
	{
		return FECACommandResult::Error(Revision > 0
			? FString::Printf(TEXT("Could not load depot revision %d. Check the file is under source control and the revision exists."), Revision)
			: TEXT("Could not load depot version. Is the file under source control?"));
	}

	UWidgetBlueprint* OldWBP = Cast<UWidgetBlueprint>(OldPackage->FindAssetInPackage());
	if (!OldWBP)
	{
		return FECACommandResult::Error(TEXT("Depot version is not a Widget Blueprint"));
	}

	TSharedPtr<FJsonObject> ResultObj = MakeResult();
	ResultObj->SetStringField(TEXT("widget_path"), WidgetPath);
	ResultObj->SetStringField(TEXT("current_class"), NewWBP->GetName());

	if (bAllCategories || Categories.Contains(TEXT("widgets")))
	{
		ResultObj->SetObjectField(TEXT("widget_tree"), DiffWidgetTrees(OldWBP, NewWBP));
	}
	if (bAllCategories || Categories.Contains(TEXT("bindings")))
	{
		ResultObj->SetObjectField(TEXT("mvvm_bindings"), DiffMVVMBindings(OldWBP, NewWBP));
	}
	if (bAllCategories || Categories.Contains(TEXT("graphs")))
	{
		ResultObj->SetObjectField(TEXT("graphs"), DiffGraphs(OldWBP, NewWBP));
	}
	if (bAllCategories || Categories.Contains(TEXT("properties")))
	{
		ResultObj->SetObjectField(TEXT("properties"), DiffProperties(OldWBP, NewWBP));
	}
	if (bAllCategories || Categories.Contains(TEXT("variables")))
	{
		ResultObj->SetObjectField(TEXT("variables"), DiffVariables(OldWBP, NewWBP));
	}

	// Cleanup temp package - must clear dirty flag or PIE will try to save it
	if (OldPackage)
	{
		OldPackage->SetDirtyFlag(false);
		OldPackage->ClearFlags(RF_Standalone);
		OldPackage->MarkAsGarbage();
	}

	return FECACommandResult::Success(ResultObj);
}
