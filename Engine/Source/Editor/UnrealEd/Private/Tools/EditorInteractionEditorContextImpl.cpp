// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// UnrealEd-side implementation of the EITF-owned IEditorInteractionEditorAccess. Registered from
// RegisterUnrealEdEditorProviders() (mirrors the Landscape static-lighting provider wiring) so EITF
// interactions can reach GEditor / GUnrealEd / FSnappingUtils / ULevelEditorViewportSettings without
// EITF linking UnrealEd.

#include "EditorInteractionEditorContext.h"

#if WITH_EDITOR

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorModeManager.h"
#include "UnrealEdGlobals.h"
#include "EditorViewportClient.h"
#include "LevelEditorViewport.h"
#include "SnappingUtils.h"
#include "ComponentVisualizerManager.h"
#include "Subsystems/BrushEditingSubsystem.h"
#include "EditorSubsystem.h"
#include "Tools/DefaultEdMode.h"
#include "EditorDirectories.h"
#include "EditorViewportCommands.h"
#include "Tools/EditorComponentSourceFactory.h"
#include "ComponentSourceInterfaces.h"
#include "Elements/Actor/ActorElementEditorWorldInterface.h"
#include "Elements/Component/ComponentElementEditorWorldInterface.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "InteractiveToolsContext.h"
#include "Tools/EdModeInteractiveToolsContext.h"

namespace UE::EditorInteractiveToolsFramework::Private
{

class FEditorInteractionEditorAccessImpl final : public IEditorInteractionEditorAccess
{
public:
	// --- ULevelEditorViewportSettings scalar members ---
	virtual bool GetTransparentBoxSelection() const override { return GetDefault<ULevelEditorViewportSettings>()->bTransparentBoxSelection; }
	virtual bool GetStrictBoxSelection() const override { return GetDefault<ULevelEditorViewportSettings>()->bStrictBoxSelection; }
	virtual bool GetInvertMouseLookYAxis() const override { return GetDefault<ULevelEditorViewportSettings>()->bInvertMouseLookYAxis; }
	virtual bool GetInvertOrbitYAxis() const override { return GetDefault<ULevelEditorViewportSettings>()->bInvertOrbitYAxis; }
	virtual bool GetInvertMiddleMousePan() const override { return GetDefault<ULevelEditorViewportSettings>()->bInvertMiddleMousePan; }
	virtual bool GetWorldSpaceVerticalPan() const override { return GetDefault<ULevelEditorViewportSettings>()->bWorldSpaceVerticalPan; }
	virtual bool GetInvertRightMouseDollyYAxis() const override { return GetDefault<ULevelEditorViewportSettings>()->bInvertRightMouseDollyYAxis; }
	virtual float GetMouseSensitivty() const override { return GetDefault<ULevelEditorViewportSettings>()->MouseSensitivty; }
	virtual bool GetEnableViewportHoverFeedback() const override { return GetDefault<ULevelEditorViewportSettings>()->bEnableViewportHoverFeedback; }
	virtual bool GetCenterZoomAroundCursor() const override { return GetDefault<ULevelEditorViewportSettings>()->bCenterZoomAroundCursor; }
	virtual float GetMinimumOrthographicZoom() const override { return GetDefault<ULevelEditorViewportSettings>()->MinimumOrthographicZoom; }
	virtual int32 GetMeasuringToolUnits() const override { return static_cast<int32>(GetDefault<ULevelEditorViewportSettings>()->MeasuringToolUnits.GetValue()); }
	virtual int32 GetMarqueeSelectionMode() const override { return static_cast<int32>(GetDefault<ULevelEditorViewportSettings>()->MarqueeSelectionMode); }
	virtual int32 GetCurrentRotGridSize() const override { return GetDefault<ULevelEditorViewportSettings>()->CurrentRotGridSize; }

	virtual bool IsGridEnabled() const override { return GetDefault<ULevelEditorViewportSettings>()->GridEnabled != 0; }
	virtual bool IsRotGridEnabled() const override { return GetDefault<ULevelEditorViewportSettings>()->RotGridEnabled != 0; }
	virtual bool IsSnapScaleEnabled() const override { return GetDefault<ULevelEditorViewportSettings>()->SnapScaleEnabled != 0; }

	virtual bool IsSnapToSurfaceEnabled() const override { return GetDefault<ULevelEditorViewportSettings>()->SnapToSurface.bEnabled; }
	virtual float GetSnapToSurfaceOffset() const override { return GetDefault<ULevelEditorViewportSettings>()->SnapToSurface.SnapOffsetExtent; }
	virtual void SetSnapToSurfaceEnabled(bool bEnabled) override { GetMutableDefault<ULevelEditorViewportSettings>()->SnapToSurface.bEnabled = bEnabled; }
	virtual void SetAllowTranslateRotateZWidget(bool bAllow) override { GetMutableDefault<ULevelEditorViewportSettings>()->bAllowTranslateRotateZWidget = bAllow; }

	// --- ULevelEditorViewportSettings members mirrored by UTransformGizmoEditorSettings ---
	virtual bool GetAllowArcballRotate() const override { return GetDefault<ULevelEditorViewportSettings>()->bAllowArcballRotate; }
	virtual bool GetAllowScreenRotate() const override { return GetDefault<ULevelEditorViewportSettings>()->bAllowScreenRotate; }
	virtual bool GetAllowEditWidgetAxisDisplay() const override { return GetDefault<ULevelEditorViewportSettings>()->bAllowEditWidgetAxisDisplay; }
	virtual bool GetAllowTranslateRotateZWidget() const override { return GetDefault<ULevelEditorViewportSettings>()->bAllowTranslateRotateZWidget; }

	virtual void SetAllowArcballRotate(bool bAllow) override { GetMutableDefault<ULevelEditorViewportSettings>()->bAllowArcballRotate = bAllow; }
	virtual void SetAllowScreenRotate(bool bAllow) override { GetMutableDefault<ULevelEditorViewportSettings>()->bAllowScreenRotate = bAllow; }
	virtual void SetAllowEditWidgetAxisDisplay(bool bAllow) override { GetMutableDefault<ULevelEditorViewportSettings>()->bAllowEditWidgetAxisDisplay = bAllow; }

	virtual void SaveViewportSettingsConfig() override { GetMutableDefault<ULevelEditorViewportSettings>()->SaveConfig(); }

	virtual FDelegateHandle RegisterViewportSettingsChangedHandler(TFunction<void(int32)> Handler) override
	{
		return GetMutableDefault<ULevelEditorViewportSettings>()->OnSettingChanged().AddLambda(
			[Handler = MoveTemp(Handler)](FName InPropertyName)
			{
				static const FName AllowArcballRotateName = GET_MEMBER_NAME_CHECKED(ULevelEditorViewportSettings, bAllowArcballRotate);
				static const FName AllowScreenRotateName = GET_MEMBER_NAME_CHECKED(ULevelEditorViewportSettings, bAllowScreenRotate);
				static const FName AllowEditWidgetAxisDisplayName = GET_MEMBER_NAME_CHECKED(ULevelEditorViewportSettings, bAllowEditWidgetAxisDisplay);
				static const FName AllowTranslateRotateZWidgetName = GET_MEMBER_NAME_CHECKED(ULevelEditorViewportSettings, bAllowTranslateRotateZWidget);

				if (InPropertyName == AllowArcballRotateName)
				{
					Handler(static_cast<int32>(EViewportSettingChange::AllowArcballRotate));
				}
				else if (InPropertyName == AllowScreenRotateName)
				{
					Handler(static_cast<int32>(EViewportSettingChange::AllowScreenRotate));
				}
				else if (InPropertyName == AllowEditWidgetAxisDisplayName)
				{
					Handler(static_cast<int32>(EViewportSettingChange::AllowEditWidgetAxisDisplay));
				}
				else if (InPropertyName == AllowTranslateRotateZWidgetName)
				{
					Handler(static_cast<int32>(EViewportSettingChange::AllowTranslateRotateZWidget));
				}
			});
	}

	virtual void UnregisterViewportSettingsChangedHandler(FDelegateHandle Handle) override
	{
		GetMutableDefault<ULevelEditorViewportSettings>()->OnSettingChanged().Remove(Handle);
	}

	// --- GEditor grid accessors ---
	virtual float GetGridSize() const override { return GEditor->GetGridSize(); }
	virtual float GetScaleGridSize() const override { return GEditor->GetScaleGridSize(); }
	virtual TArray<float> GetCurrentRotationGridArray() const override { return GEditor->GetCurrentRotationGridArray(); }
	virtual bool UsePercentageBasedScaling() const override { return GEditor->UsePercentageBasedScaling(); }

	// --- GEditor / GUnrealEd verbs ---
	virtual void UpdatePivotLocationForSelection(bool bOnChange) override
	{
		GUnrealEd->UpdatePivotLocationForSelection(bOnChange);
	}

	virtual bool ComponentVisHandleBoxSelect(const FBox& InBox, void* ViewportClient, FViewport* InViewport) override
	{
		return GUnrealEd->ComponentVisManager.HandleBoxSelect(InBox, static_cast<FEditorViewportClient*>(ViewportClient), InViewport);
	}

	virtual bool ComponentVisHandleFrustumSelect(const FConvexVolume& InFrustum, void* ViewportClient, FViewport* InViewport) override
	{
		return GUnrealEd->ComponentVisManager.HandleFrustumSelect(InFrustum, static_cast<FEditorViewportClient*>(ViewportClient), InViewport);
	}

	virtual bool ComponentVisIsActive() const override
	{
		return GUnrealEd->ComponentVisManager.IsActive();
	}

	virtual void SnapPointToGrid(FVector& Point, const FVector& GridBase) override
	{
		FSnappingUtils::SnapPointToGrid(Point, GridBase);
	}

	virtual void ClearSnappingHelpers(bool bClearImmediately) override
	{
		FSnappingUtils::ClearSnappingHelpers(bClearImmediately);
	}

	virtual void SelectBSPSurf(UModel* InModel, int32 iSurf, bool bSelected, bool bNoteSelectionChange) override
	{
		GEditor->SelectBSPSurf(InModel, iSurf, bSelected, bNoteSelectionChange);
	}

	virtual bool ExecEditorCommand(UWorld* InWorld, const TCHAR* Cmd) override
	{
		return GUnrealEd->Exec(InWorld, Cmd);
	}

	virtual bool IsGeometryEditorModeActive() override
	{
		UBrushEditingSubsystem* BrushSubsystem = GEditor->GetEditorSubsystem<UBrushEditingSubsystem>();
		return BrushSubsystem ? BrushSubsystem->IsGeometryEditorModeActive() : false;
	}

	virtual void BroadcastDollyPerspectiveCamera(const FVector& Drag, int32 ViewIndex) override
	{
		FEditorDelegates::OnDollyPerspectiveCamera.Broadcast(Drag, ViewIndex);
	}

	virtual void RedrawAllViewports() override
	{
		if (GEditor)
		{
			GEditor->RedrawAllViewports();
		}
	}

	virtual FName GetAssetDefaultModeID() const override
	{
		return FAssetEdModes::EM_AssetDefault;
	}

	virtual FString GetLastGenericSaveDirectory() const override
	{
		return FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_SAVE);
	}

	virtual FString GetLastGenericOpenDirectory() const override
	{
		return FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN);
	}

	virtual TSharedPtr<FUICommandInfo> GetViewportCurrentTRSSnapToggleCommand() const override
	{
		return FEditorViewportCommands::IsRegistered() ? FEditorViewportCommands::Get().CurrentTRSSnapToggle : nullptr;
	}

	virtual TSharedPtr<FUICommandInfo> GetViewportSurfaceSnappingCommand() const override
	{
		return FEditorViewportCommands::IsRegistered() ? FEditorViewportCommands::Get().SurfaceSnapping : nullptr;
	}

	virtual TUniquePtr<FComponentTargetFactory> CreateStaticMeshComponentTargetFactory() const override
	{
		return TUniquePtr<FComponentTargetFactory>{new FStaticMeshComponentTargetFactory{}};
	}

	virtual UClass* GetActorElementEditorWorldInterfaceClass() const override
	{
		return UActorElementEditorWorldInterface::StaticClass();
	}

	virtual UClass* GetComponentElementEditorWorldInterfaceClass() const override
	{
		return UComponentElementEditorWorldInterface::StaticClass();
	}

	virtual UE::Widget::EWidgetMode GetLevelEditorWidgetMode() const override { return GLevelEditorModeTools().GetWidgetMode(); }
	virtual void SetLevelEditorWidgetMode(UE::Widget::EWidgetMode InWidgetMode) override { GLevelEditorModeTools().SetWidgetMode(InWidgetMode); }

	virtual USubsystem* GetEditorSubsystem(TSubclassOf<USubsystem> SubsystemClass) const override
	{
		// The interface expresses the class through USubsystem (Engine-reachable base) since
		// UEditorSubsystem lives in the EditorSubsystem module; narrow it back before forwarding.
		const TSubclassOf<UEditorSubsystem> EditorSubsystemClass(*SubsystemClass);
		return EditorSubsystemClass ? GEditor->GetEditorSubsystemBase(EditorSubsystemClass) : nullptr;
	}

	virtual FEditorViewportClientBase* GetFocusedViewportClient(const UInteractiveToolsContext* ToolsContext) const override
	{
		const UModeManagerInteractiveToolsContext* ModeManagerContext = Cast<UModeManagerInteractiveToolsContext>(ToolsContext);
		return ModeManagerContext ? ModeManagerContext->GetFocusedViewportClient() : nullptr;
	}

	virtual IEditorModeInteractionContext* GetParentModeManager(const UInteractiveToolsContext* ToolsContext) const override
	{
		const UEditorInteractiveToolsContext* EditorContext = Cast<UEditorInteractiveToolsContext>(ToolsContext);
		return EditorContext ? EditorContext->GetParentEditorModeManager() : nullptr;
	}

	virtual IEditorModeInteractionContext* GetModeInteractionContext(FEditorModeTools* ModeTools) const override
	{
		return ModeTools;
	}

	virtual IEditorModeInteractionContext* GetLevelEditorModeContext() const override
	{
		return &GLevelEditorModeTools();
	}

	virtual bool IsEditorAvailable() const override
	{
		return GEditor != nullptr;
	}

	virtual TArray<FEditorViewportClientBase*> GetAllViewportClients() const override
	{
		TArray<FEditorViewportClientBase*> Result;
		if (ensure(GEditor))
		{
			const TArray<FEditorViewportClient*>& Clients = GEditor->GetAllViewportClients();
			Result.Reserve(Clients.Num());
			for (FEditorViewportClient* Client : Clients)
			{
				Result.Add(Client);
			}
		}
		return Result;
	}

	virtual TArray<FEditorViewportClientBase*> GetLevelViewportClients() const override
	{
		TArray<FEditorViewportClientBase*> Result;
		if (ensure(GEditor))
		{
			const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
			Result.Reserve(Clients.Num());
			for (FLevelEditorViewportClient* Client : Clients)
			{
				Result.Add(Client);
			}
		}
		return Result;
	}

	virtual FDelegateHandle RegisterViewportClientListChangedHandler(TFunction<void()> Callback) override
	{
		return ensure(GEditor) ? GEditor->OnViewportClientListChanged().AddLambda(MoveTemp(Callback)) : FDelegateHandle();
	}

	virtual void UnregisterViewportClientListChangedHandler(FDelegateHandle Handle) override
	{
		if (ensure(GEditor))
		{
			GEditor->OnViewportClientListChanged().Remove(Handle);
		}
	}

	virtual FDelegateHandle RegisterLevelViewportClientListChangedHandler(TFunction<void()> Callback) override
	{
		return ensure(GEditor) ? GEditor->OnLevelViewportClientListChanged().AddLambda(MoveTemp(Callback)) : FDelegateHandle();
	}

	virtual void UnregisterLevelViewportClientListChangedHandler(FDelegateHandle Handle) override
	{
		if (ensure(GEditor))
		{
			GEditor->OnLevelViewportClientListChanged().Remove(Handle);
		}
	}
};

static FEditorInteractionEditorAccessImpl GEditorInteractionEditorAccessImpl;

} // namespace UE::EditorInteractiveToolsFramework::Private

void RegisterEditorInteractionEditorContext()
{
	IEditorInteractionEditorAccess::Set(&UE::EditorInteractiveToolsFramework::Private::GEditorInteractionEditorAccessImpl);
}

void UnregisterEditorInteractionEditorContext()
{
	IEditorInteractionEditorAccess::Set(nullptr);
}

#endif // WITH_EDITOR
