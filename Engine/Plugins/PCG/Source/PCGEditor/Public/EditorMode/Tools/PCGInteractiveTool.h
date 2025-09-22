// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveTool.h"
#include "InteractiveToolManager.h"

#include "PCGInteractiveTool.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(OnPCGInteractiveToolWarningChanged, const FText& Warning);

class UPCGComponent;
class UPCGInteractiveToolSettings;

UCLASS(Abstract, Transient)
class PCGEDITOR_API UPCGInteractiveTool : public UInteractiveTool
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	// ~End UInteractiveTool interface

	virtual void OnRefresh();
	virtual void SetTargetActor(AActor* InTargetActor);
	virtual TWeakObjectPtr<AActor> GetTargetActor() const;
	
	UWorld* GetContextualWorld() const;
	UWorld* GetContextualWorldChecked() const;

	OnPCGInteractiveToolWarningChanged OnToolWarningChanged;

	void ApplyTool() const;

protected:
	/** Functionality to execute when the tool is applied. This must be defined in the subclass. */
	virtual void ApplyToolInternal() const PURE_VIRTUAL(UPCGInteractiveTool::ApplyToolInternal, return;)
	
	/** The concrete class of the tool. This must be defined in the subclass. */
	virtual TSubclassOf<UPCGInteractiveToolSettings> GetSettingsClass() const PURE_VIRTUAL(UPCGInteractiveTool::GetSettingsClass, return nullptr;)

	/** Set the warning for the tool. */
	virtual void SetWarning(const FText& Warning) const;
	/** Clear the warning for the tool. */
	virtual void ClearWarning() const;
	/** Notify the tool of an error to log, display, and optionally toast. */
	virtual void NotifyError(const FText& ErrorMessage) const;

	// @todo_pcg: Convert to a target object, rather than actor and component, to ease transition into SceneGraph
	/** The tool can work directly on this temporary actor until effects are applied. */
	TWeakObjectPtr<AActor> WorkingActor = nullptr;
	/** The tool can work directly on this temporary PCG component until effects are applied. */
	TWeakObjectPtr<UPCGComponent> WorkingComponent = nullptr;

public:
	UPROPERTY(EditAnywhere, Category = "Tool Settings", meta = (ShowOnlyInnerProperties))
	TObjectPtr<UPCGInteractiveToolSettings> ToolSettings = nullptr;

private:
	TWeakObjectPtr<UWorld> TargetWorld = nullptr;
	mutable FText WarningMessage;

	/** The current time left before a graph refresh (in seconds). */
	float GraphRefreshTimer = 0.f;
};
