// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolCommon.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneQueryHelpers.h"

#include "BaseBehaviors/BehaviorTargetInterfaces.h"

#include "PCGQueryTool.generated.h"

class AActor;
class HHitProxy;
class UActorComponent;
class USingleClickInputBehavior;

namespace PCGIsolateTool
{
	/** Extracts (like Clear PCG Link) content from the target actor, assuming it has a PCG component, into a PCG Isolated Actor. */
	AActor* Isolate(AActor* Actor, const TArray<FName>& RequiredTags);
}

/**
* Simple editor tool to gather information from a picked object in the world. 
* By default logs visited hierarchy tags (from touched component, to actor, ...) but can be reimplemented in a derived class.
*/
UCLASS()
class UPCGQueryTool : public UPCGInteractiveTool, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~End UInteractiveTool interface

	//~Begin UPCGInteractiveTool interface
	virtual bool RequiresSettings() const override { return false; }
	//~End UPCGInteractiveTool interface

	//~Begin IClickBehaviorTarget interface
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPosition) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPosition) override;
	//~End IClickBehaviorTarget interface

	static FName StaticGetToolTag();

protected:
	HHitProxy* GetHitProxy(const FInputDeviceRay& ClickPosition) const;
	UActorComponent* GetHitComponent(HHitProxy* HitProxy) const;
	UActorComponent* GetHitComponent(const FInputDeviceRay& ClickPosition) const;
	virtual void OnHitProxy(HHitProxy* HitProxy, UActorComponent* HitComponent, int InstanceIndex);
	void VisitHierarchy(UActorComponent* HitComponent, int32 InstanceIndex, TFunctionRef<void(UActorComponent*, AActor*, int32)> Func);

private:
	UPROPERTY(Instanced)
	TObjectPtr<USingleClickInputBehavior> ClickBehavior = nullptr;
};

UCLASS(Transient)
class UPCGQueryToolBuilder : public UPCGInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;

	void SetToolClass(TSubclassOf<UPCGQueryTool> InClass);

private:
	UPROPERTY()
	TSubclassOf<UPCGQueryTool> ToolClass = nullptr;
};

UCLASS()
class UPCGInteractiveToolSettings_Isolate : public UPCGInteractiveToolBaseSettings
{
	GENERATED_BODY()

public:
	virtual void Apply(UInteractiveTool* OwningTool) override;
	virtual bool IsSelectionAllowed(AActor* InActor, bool bInSelection) const override;
	virtual FName GetToolTag() const override;
	//virtual const UScriptStruct* GetWorkingDataType() const { return nullptr; }

	UPROPERTY(VisibleAnywhere, Category = PCG)
	TWeakObjectPtr<AActor> SelectedActor;

	UPROPERTY(VisibleAnywhere, Category = PCG)
	TSet<FName> Tags;

	UPROPERTY(VisibleAnywhere, Category = PCG)
	int32 InstanceIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = PCG)
	TArray<FName> SelectedTags;
};

/**
* Tool that extracts the artifacts (through Clear PCG Link) from an actor with a PCG component according to selected tags.
* Tags are gathered through picking (from the Query tool), and listed so the user can choose a combination.
*/
UCLASS()
class UPCGIsolateTool : public UPCGQueryTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	//~End UInteractiveTool interface

	//~Begin UPCGInteractiveTool interface
	virtual bool RequiresSettings() const override { return true; }
	//~End UPCGInteractiveTool interface

	static FName StaticGetToolTag();

protected:
	//~Begin UPCGQueryTool interface
	virtual void OnHitProxy(HHitProxy* HitProxy, UActorComponent* HitComponent, int InstanceIndex) override;
	//~End UPCGQueryTool interface

	UPCGInteractiveToolSettings_Isolate* GetSettings() const;

	UPROPERTY(Transient)
	TObjectPtr<UPCGInteractiveToolSettings_Isolate> ToolSettings;
};