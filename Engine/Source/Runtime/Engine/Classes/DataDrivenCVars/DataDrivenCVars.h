// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "Subsystems/EngineSubsystem.h"

#include "DataDrivenCVars.generated.h"

#define DATADRIVENCVAR_WITH_TOOLTIPS WITH_EDITORONLY_DATA

/**
 * The DataDrivenCVarEngineSubsystem allows users to bind a callback that's fired any time a data driven cvar changes value
 * This can be useful to catch changes from a data driven cvar that hasn't been registered yet or to bind from blueprint
 */
UCLASS(DisplayName = "DataDrivenCVars", MinimalAPI)
class UDataDrivenCVarEngineSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnDataDrivenCVarChanged, FString, CVarName);

	UPROPERTY(BlueprintAssignable, Category = "DataDrivenCVar")
	FOnDataDrivenCVarChanged OnDataDrivenCVarDelegate;
};

/**
 * What cvar type this data driven cvar will represent
 */
UENUM(BlueprintType)
enum class FDataDrivenCVarType : uint8
{
	CVarFloat,
	CVarInt,
	CVarBool
};

/**
 * A single data driven cvar regisration
 */
USTRUCT(BlueprintType)
struct FDataDrivenConsoleVariable
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar")
	FName Name;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar")
	FString ToolTip;
#endif

	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar", meta = (InlineCategoryProperty))
	FDataDrivenCVarType Type = FDataDrivenCVarType::CVarInt;

	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar", meta = (EditCondition = "Type == FDataDrivenCVarType::CVarBool", EditConditionHides))
	bool DefaultValueBool = false;

	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar", meta = (EditCondition = "Type == FDataDrivenCVarType::CVarInt", EditConditionHides))
	int32 DefaultValueInt = 0;

	UPROPERTY(EditAnywhere, config, Category = "DataDrivenCVar", meta = (EditCondition = "Type == FDataDrivenCVarType::CVarFloat", EditConditionHides))
	float DefaultValueFloat = 0.0f;

	const FString& GetToolTip() const;
};

/**
 * 
 */
UCLASS(config = Engine, defaultconfig, meta = (DisplayName = "Data Driven CVars"))
class UDataDrivenConsoleVariableSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static ENGINE_API void OnDataDrivenChange(IConsoleVariable* CVar);

protected:
	virtual FName GetCategoryName() const override;

	virtual void BeginDestroy() override;
	virtual void PostInitProperties() override;
	virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	void RegisterCVars();

	UPROPERTY(config, EditAnywhere, Category = "DataDrivenCVar")
	TArray<FDataDrivenConsoleVariable> CVarsArray;

	// Used to back up the current state before any changes
	TSet<FName> RegisteredCVars;
};
