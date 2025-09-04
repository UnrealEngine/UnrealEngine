// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdMode.h"
#include "SkeletalMeshModelingModeToolExtensions.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "TargetInterfaces/MeshTargetInterfaceTypes.h"

#include "SkeletalMeshModelingToolsEditorMode.generated.h"

//class FStylusStateTracker;
class FSkeletalMeshModelingToolsEditorModeToolkit;
class UEdModeInteractiveToolsContext;
class ISkeletalMeshNotifier;
class ISkeletalMeshEditorBinding;
class ISkeletalMeshEditingInterface;
class HHitProxy;
class UDebugSkelMeshComponent;
class ISkeletalMeshEditor;
enum class EToolManagerToolSwitchMode;
class FTabManager;
enum class EToolSide;
enum class EToolShutdownType : uint8;
struct FToolBuilderState;

namespace UE
{
	class IInteractiveToolCommandsInterface;
}

UCLASS()
class USkeletalMeshModelingToolsEditorMode : 
	public UBaseLegacyWidgetEdMode
{
	GENERATED_BODY()
public:
	const static FEditorModeID Id;	

	USkeletalMeshModelingToolsEditorMode();
	explicit USkeletalMeshModelingToolsEditorMode(FVTableHelper& Helper);
	virtual ~USkeletalMeshModelingToolsEditorMode() override;

	// UEdMode overrides
	virtual void Initialize() override;
	virtual void Enter() override;
	virtual void Exit() override;
	virtual void CreateToolkit() override;
	virtual bool IsCompatibleWith(FEditorModeID OtherModeID) const override;
	virtual bool UsesTransformWidget() const override { return false; };
	virtual bool UsesPropertyWidgets() const override { return false; };
	virtual void Tick(FEditorViewportClient* InViewportClient, float InDeltaTime) override;
	virtual bool HandleClick(FEditorViewportClient* InViewportClient, HHitProxy *HitProxy, const FViewportClick &Click) override;
	virtual bool ComputeBoundingBoxForViewportFocus(AActor* Actor, UPrimitiveComponent* PrimitiveComponent, FBox& InOutBox) const override;
	virtual bool UsesToolkits() const override { return true; }
	virtual bool ShouldToolStartBeAllowed(const FString& ToolIdentifier) const override;

	// binding
	void SetEditorBinding(const TWeakPtr<ISkeletalMeshEditor>& InSkeletalMeshEditor);
	TSharedPtr<ISkeletalMeshEditorBinding> GetEditorBinding();
	
	USkeletalMesh* GetSkeletalMesh() const;
	
	bool CanSetEditingLOD();
	void SetEditingLOD(EMeshLODIdentifier EditingLOD);
	EMeshLODIdentifier GetEditingLOD();
	
	void HideSkeletonForTool();	
	void ShowSkeletonForTool();
	const TArray<FTransform>& GetComponentSpaceBoneTransforms() const;
	void ToggleBoneManipulation(bool bEnable);


	TSharedPtr<FTabManager> GetAssociatedTabManager();
	FSimpleMulticastDelegate& OnInitialized() { return OnInitializedDelegate; }
	
protected:
	virtual void OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;
	void OnToolPostBuild(UInteractiveToolManager* InToolManager, EToolSide InSide, UInteractiveTool* InBuiltTool, UInteractiveToolBuilder* InToolBuilder, const FToolBuilderState& ToolState);
	void OnToolEndedWithStatus(UInteractiveToolManager* Manager, UInteractiveTool* Tool, EToolShutdownType ShutdownType);
private:

	TWeakPtr<ISkeletalMeshEditor> Editor;
	TWeakPtr<ISkeletalMeshEditorBinding> EditorBinding;
	TWeakObjectPtr<USkeletalMesh> SkeletalMesh;
	
	EMeshLODIdentifier EditingLOD;
	
	// Stylus support is currently disabled; this is left in for reference if/when it is brought back
	//TUniquePtr<FStylusStateTracker> StylusStateTracker;

	// we restore previous switch tool behavior when exiting this mode
	EToolManagerToolSwitchMode ToolSwitchModeToRestoreOnExit;

	static ISkeletalMeshEditingInterface* GetSkeletonInterface(UInteractiveTool* InTool);

	UDebugSkelMeshComponent* GetSkelMeshComponent() const;

	bool bDeactivateOnPIEStartStateToRestore;

	ESkeletonDrawMode GetSkeletalMeshSkeletonDrawMode() const;
	void SetSkeletalMeshSkeletonDrawMode(ESkeletonDrawMode DrawMode) const;
	ESkeletonDrawMode GetCurrentSkeletonDrawMode() const;
	
	ESkeletonDrawMode SavedSkeletonDrawMode = ESkeletonDrawMode::Default;

	
	void RegisterExtensions();
	// Support extension tools having their own hotkey classes
	TMap<FString, FExtensionToolDescription> ExtensionToolToInfo;
	// Note: this will only work when the given tool is active, because we get the tool identifier
	//  out of the manager using GetActiveToolName
	bool TryGetExtensionToolCommandGetter(UInteractiveToolManager* InManager, const UInteractiveTool* InTool, 
		TFunction<const UE::IInteractiveToolCommandsInterface&()>& OutGetter) const;
	// Used to unbind extension tool commands
	TFunction<const UE::IInteractiveToolCommandsInterface& ()> ExtensionToolCommandsGetter;

	FSimpleMulticastDelegate OnInitializedDelegate;
};
