// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolCommon.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneQueryHelpers.h"

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "BaseBehaviors/SingleClickBehavior.h"
#include "SingleSelectionTool.h"

#include "PCGSelectTool.generated.h"

class USingleClickOrDragInputBehavior;
class UPCGDefaultExecutionSource;

UCLASS(BlueprintType)
class PCGEDITOR_API UPCGInteractiveToolSettings_Select : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

public:
	UPCGInteractiveToolSettings_Select() = default;

	static FName StaticGetToolTag();

	// ~Begin UPCGInteractiveToolSettings interface
	virtual const UScriptStruct* GetWorkingDataType() const override;
	virtual FName GetToolTag() const override;
	virtual bool CanHandleMultipleActorSelection() const override { return true; }
	// ~End UPCGInteractiveToolSettings interface
};

UCLASS(Experimental)
class PCGEDITOR_API UPCGSelectTool : public USingleSelectionTool
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	// ~End UInteractiveTool interface

	void SetSelectedActors(const TArray<AActor*>& Actors);
private:
	void DeleteGeneratedPCGComponent(TWeakObjectPtr<UPCGComponent> GeneratedPCGComponent);

	UPROPERTY(Transient)
	TObjectPtr<UPCGInteractiveToolSettings_Select> ToolSettings;

	UPROPERTY(Transient)
	TObjectPtr<UPCGDefaultExecutionSource> PCGDefaultExecutionSource;

	UPROPERTY(Transient)
	TArray<FSoftObjectPath> SelectedActors;
};

UCLASS(Transient)
class PCGEDITOR_API UPCGSelectToolBuilder : public UPCGInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};
