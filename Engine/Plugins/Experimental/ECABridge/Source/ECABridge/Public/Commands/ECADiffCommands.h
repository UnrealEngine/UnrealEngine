// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

/**
 * Diff a Widget Blueprint against its Perforce depot version.
 * Returns structured semantic diffs for widget tree, MVVM bindings,
 * event graph, and property values.
 */
class FECACommand_DiffWidgetBlueprint : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("diff_widget_blueprint"); }
	virtual FString GetDescription() const override { return TEXT("Compare a Widget Blueprint against its depot (Perforce) version. Returns structured diffs for widget tree, MVVM bindings, graphs, and properties."); }
	virtual FString GetCategory() const override { return TEXT("Blueprint"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Asset path of the Widget Blueprint (e.g. /Game/Plugins/FM/PilgrimProVocalsUI/...)"), true },
			{ TEXT("categories"), TEXT("string"), TEXT("Comma-separated diff categories: 'widgets', 'bindings', 'graphs', 'properties', 'variables'. Default: all"), false },
			{ TEXT("revision"), TEXT("integer"), TEXT("Depot revision to compare against. Default: head (#have)"), false }
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;

private:
	UPackage* LoadDepotVersion(const FString& PackagePath, int32 Revision = -1);
	TSharedPtr<FJsonObject> DiffWidgetTrees(class UWidgetBlueprint* OldWBP, class UWidgetBlueprint* NewWBP);
	TSharedPtr<FJsonObject> DiffMVVMBindings(class UWidgetBlueprint* OldWBP, class UWidgetBlueprint* NewWBP);
	TSharedPtr<FJsonObject> DiffGraphs(class UWidgetBlueprint* OldWBP, class UWidgetBlueprint* NewWBP);
	TSharedPtr<FJsonObject> DiffProperties(class UWidgetBlueprint* OldWBP, class UWidgetBlueprint* NewWBP);
	TSharedPtr<FJsonObject> DiffVariables(class UWidgetBlueprint* OldWBP, class UWidgetBlueprint* NewWBP);
};

// Registration in ECADiffCommands.cpp
