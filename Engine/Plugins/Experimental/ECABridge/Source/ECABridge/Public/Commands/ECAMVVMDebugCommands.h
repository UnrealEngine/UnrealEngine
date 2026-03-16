// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

/**
 * Get live ViewModel property values at runtime.
 * Works during PIE — reads actual property values from live VM instances.
 */
class FECACommand_GetViewmodelValues : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_viewmodel_values"); }
	virtual FString GetDescription() const override { return TEXT("Read live ViewModel property values at runtime (PIE). Returns current values of all properties on matching ViewModel instances."); }
	virtual FString GetCategory() const override { return TEXT("MVVM"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("viewmodel_class"), TEXT("string"), TEXT("ViewModel class name (e.g. 'PilgrimProVocalsVM'). Finds all live instances of this class."), false },
			{ TEXT("widget_class"), TEXT("string"), TEXT("UserWidget class name to find live instances of, then read their attached ViewModels."), false },
			{ TEXT("property_filter"), TEXT("string"), TEXT("Comma-separated property names to include. If empty, returns all properties."), false },
			{ TEXT("field_notify_only"), TEXT("boolean"), TEXT("If true, only return FieldNotify-declared properties. Default: false"), false }
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;

private:
	TSharedPtr<FJsonObject> SerializeViewModel(UObject* VM, const TSet<FName>& PropertyFilter, bool bFieldNotifyOnly);
	TSharedPtr<FJsonObject> SerializeWidgetViewModels(class UUserWidget* Widget, const TSet<FName>& PropertyFilter, bool bFieldNotifyOnly);
};

/**
 * List all live ViewModel instances in the current world.
 * Useful for discovering what VMs exist at runtime before querying specific values.
 */
class FECACommand_ListLiveViewmodels : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("list_live_viewmodels"); }
	virtual FString GetDescription() const override { return TEXT("List all live ViewModel instances and MVVM-bound widgets currently in memory during PIE. ViewModels and widget views are listed separately."); }
	virtual FString GetCategory() const override { return TEXT("MVVM"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("class_filter"), TEXT("string"), TEXT("Optional class name substring to filter by (e.g. 'Pilgrim' to show only Pilgrim VMs)."), false }
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

// Registration in ECAMVVMDebugCommands.cpp
