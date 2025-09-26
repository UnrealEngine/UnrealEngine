// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneQueryHelpers.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"

#include "PCGCreateVolumeTool.generated.h"

UCLASS()
class PCGEDITOR_API UPCGInteractiveToolSettings_CreateVolume : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

public:
	// ~Begin UPCGInteractiveToolSettings interface
	virtual FName GetToolTag() const override;
	virtual const UScriptStruct* GetWorkingDataType() const override;
	virtual FSoftObjectPath GetDefaultGraph() const override;
	// ~End UPCGInteractiveToolSettings interface

	bool ApplyTool(UWorld* World, FText& OutWarning) const;

	UPROPERTY(EditAnywhere, Category = "Volume")
	FVector Dimensions = FVector::OneVector * 100;

	UPROPERTY(EditAnywhere, Category = "Volume")
	FVector Location = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, Category = "Volume")
    FRotator Rotation = FRotator::ZeroRotator;

    UPROPERTY(EditAnywhere, Category = "Volume")
    FVector Scale = FVector::OneVector;

	// @todo_pcg: Origin modes: Center, Corner

	// @todo_pcg: Snap to grid
};

UCLASS(Transient, MinimalAPI)
class UPCGCreateVolumeTool : public UInteractiveTool, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveTool interface
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }

	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;
	virtual bool CanAccept() const override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	// ~End UInteractiveTool interface

	// ~Begin IClickBehaviorTarget interface
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPosition) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPosition) override;
	// ~End IClickBehaviorTarget interface

protected:
	void ApplyTool() const;
private:
	UE::PCG::EditorMode::Scene::FViewRayParams CachedRayParams;

	UPROPERTY(Transient)
	TObjectPtr<UPCGInteractiveToolSettings_CreateVolume> ToolSettings;
};

UCLASS(Transient, MinimalAPI)
class UPCGCreateVolumeToolBuilder : public UPCGInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};
