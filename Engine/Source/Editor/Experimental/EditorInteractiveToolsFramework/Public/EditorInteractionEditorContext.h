// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "Math/MathFwd.h"
#include "UObject/NameTypes.h"
#include "UnrealWidgetFwd.h"

#if WITH_EDITOR

class UWorld;
class UModel;
class UClass;
class USubsystem;
class FViewport;
class FEditorModeTools;
class FEditorViewportClientBase;
class IEditorModeInteractionContext;
class UInteractiveToolsContext;
class FUICommandInfo;
class FComponentTargetFactory;
struct FConvexVolume;

/**
 * Editor-side context for the EditorInteractiveToolsFramework module. Wraps the editor-only
 * ULevelEditorViewportSettings read-through plus the GEditor / GUnrealEd / FSnappingUtils verbs the
 * EITF interactions need, so EITF does not link UnrealEd. Implemented in UnrealEd (next to the other
 * editor providers) and registered at editor startup; EITF calls it via Get().
 *
 * Editor-only enum-typed settings are type-erased to int32 this stage (the EMeasuringToolUnits /
 * EMarqueeSelectionMode enums stay UnrealEd-owned); call sites cast to the local enum where needed.
 */
class IEditorInteractionEditorAccess
{
public:
	virtual ~IEditorInteractionEditorAccess() = default;

	// --- ULevelEditorViewportSettings scalar members ---

	/** GetDefault<ULevelEditorViewportSettings>()->bTransparentBoxSelection. */
	virtual bool GetTransparentBoxSelection() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bStrictBoxSelection. */
	virtual bool GetStrictBoxSelection() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bInvertMouseLookYAxis. */
	virtual bool GetInvertMouseLookYAxis() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bInvertOrbitYAxis. */
	virtual bool GetInvertOrbitYAxis() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bInvertMiddleMousePan. */
	virtual bool GetInvertMiddleMousePan() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bWorldSpaceVerticalPan. */
	virtual bool GetWorldSpaceVerticalPan() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bInvertRightMouseDollyYAxis. */
	virtual bool GetInvertRightMouseDollyYAxis() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->MouseSensitivty (sic, engine spelling). */
	virtual float GetMouseSensitivty() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bEnableViewportHoverFeedback. */
	virtual bool GetEnableViewportHoverFeedback() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bCenterZoomAroundCursor. */
	virtual bool GetCenterZoomAroundCursor() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->MinimumOrthographicZoom. */
	virtual float GetMinimumOrthographicZoom() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->MeasuringToolUnits (EMeasuringToolUnits erased to int32). */
	virtual int32 GetMeasuringToolUnits() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->MarqueeSelectionMode (EMarqueeSelectionMode erased to int32). */
	virtual int32 GetMarqueeSelectionMode() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->CurrentRotGridSize. */
	virtual int32 GetCurrentRotGridSize() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->GridEnabled. */
	virtual bool IsGridEnabled() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->RotGridEnabled. */
	virtual bool IsRotGridEnabled() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->SnapScaleEnabled. */
	virtual bool IsSnapScaleEnabled() const = 0;

	// --- ULevelEditorViewportSettings::SnapToSurface (FSnapToSurfaceSettings) ---

	/** GetDefault<ULevelEditorViewportSettings>()->SnapToSurface.bEnabled. */
	virtual bool IsSnapToSurfaceEnabled() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->SnapToSurface.SnapOffsetExtent. */
	virtual float GetSnapToSurfaceOffset() const = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->SnapToSurface.bEnabled = bEnabled. */
	virtual void SetSnapToSurfaceEnabled(bool bEnabled) = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->bAllowTranslateRotateZWidget = bAllow. */
	virtual void SetAllowTranslateRotateZWidget(bool bAllow) = 0;

	// --- ULevelEditorViewportSettings members mirrored by UTransformGizmoEditorSettings ---

	/** GetDefault<ULevelEditorViewportSettings>()->bAllowArcballRotate. */
	virtual bool GetAllowArcballRotate() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bAllowScreenRotate. */
	virtual bool GetAllowScreenRotate() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bAllowEditWidgetAxisDisplay. */
	virtual bool GetAllowEditWidgetAxisDisplay() const = 0;

	/** GetDefault<ULevelEditorViewportSettings>()->bAllowTranslateRotateZWidget. */
	virtual bool GetAllowTranslateRotateZWidget() const = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->bAllowArcballRotate = bAllow. */
	virtual void SetAllowArcballRotate(bool bAllow) = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->bAllowScreenRotate = bAllow. */
	virtual void SetAllowScreenRotate(bool bAllow) = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->bAllowEditWidgetAxisDisplay = bAllow. */
	virtual void SetAllowEditWidgetAxisDisplay(bool bAllow) = 0;

	/** GetMutableDefault<ULevelEditorViewportSettings>()->SaveConfig(). */
	virtual void SaveViewportSettingsConfig() = 0;

	/**
	 * Erased id for the ULevelEditorViewportSettings properties UTransformGizmoEditorSettings mirrors. The
	 * UnrealEd impl maps the real property names (GET_MEMBER_NAME_CHECKED) to these values so EITF does not
	 * reference the settings type; only these properties are forwarded through the change handler.
	 */
	enum class EViewportSettingChange : int32
	{
		AllowArcballRotate,
		AllowScreenRotate,
		AllowEditWidgetAxisDisplay,
		AllowTranslateRotateZWidget,
	};

	/**
	 * Subscribes Handler to ULevelEditorViewportSettings::OnSettingChanged(), invoking it (with the erased
	 * EViewportSettingChange id) only for the mirrored properties. Registration replaces the settings CDO's
	 * former OnSettingChanged subscription; call it once the provider exists (PostEngineInit) — see
	 * UTransformGizmoEditorSettings.
	 */
	virtual FDelegateHandle RegisterViewportSettingsChangedHandler(TFunction<void(int32 /*EViewportSettingChange*/)> Handler) = 0;

	/** Removes a handler added by RegisterViewportSettingsChangedHandler. */
	virtual void UnregisterViewportSettingsChangedHandler(FDelegateHandle Handle) = 0;

	// --- GEditor grid accessors ---

	/** GEditor->GetGridSize(). */
	virtual float GetGridSize() const = 0;

	/** GEditor->GetScaleGridSize(). */
	virtual float GetScaleGridSize() const = 0;

	/** GEditor->GetCurrentRotationGridArray() (copied out; the underlying API returns const TArray<float>&). */
	virtual TArray<float> GetCurrentRotationGridArray() const = 0;

	/** GEditor->UsePercentageBasedScaling(). */
	virtual bool UsePercentageBasedScaling() const = 0;

	// --- GEditor / GUnrealEd verbs ---

	/** GUnrealEd->UpdatePivotLocationForSelection(bOnChange). */
	virtual void UpdatePivotLocationForSelection(bool bOnChange = false) = 0;

	/**
	 * GUnrealEd->ComponentVisManager.HandleBoxSelect(InBox, ViewportClient, InViewport).
	 * ViewportClient is a type-erased FEditorViewportClientBase* (UnrealEd type; Stage C introduces the
	 * typed viewport-interaction context). The impl casts it back before forwarding.
	 */
	virtual bool ComponentVisHandleBoxSelect(const FBox& InBox, void* ViewportClient, FViewport* InViewport) = 0;

	/**
	 * GUnrealEd->ComponentVisManager.HandleFrustumSelect(InFrustum, ViewportClient, InViewport).
	 * ViewportClient is a type-erased FEditorViewportClientBase* (see ComponentVisHandleBoxSelect).
	 */
	virtual bool ComponentVisHandleFrustumSelect(const FConvexVolume& InFrustum, void* ViewportClient, FViewport* InViewport) = 0;

	/** GUnrealEd->ComponentVisManager.IsActive(). */
	virtual bool ComponentVisIsActive() const = 0;

	/** FSnappingUtils::SnapPointToGrid(Point, GridBase). */
	virtual void SnapPointToGrid(FVector& Point, const FVector& GridBase) = 0;

	/** FSnappingUtils::ClearSnappingHelpers(bClearImmediately). */
	virtual void ClearSnappingHelpers(bool bClearImmediately = false) = 0;

	/** GEditor->SelectBSPSurf(InModel, iSurf, bSelected, bNoteSelectionChange). */
	virtual void SelectBSPSurf(UModel* InModel, int32 iSurf, bool bSelected, bool bNoteSelectionChange) = 0;

	/** GUnrealEd->Exec(InWorld, Cmd) (e.g. the exact "MODE GRID=%d" / "MODE ROTGRID=%d" / "MODE SCALEGRID=%d" strings). */
	virtual bool ExecEditorCommand(UWorld* InWorld, const TCHAR* Cmd) = 0;

	/** GEditor->GetEditorSubsystem<UBrushEditingSubsystem>()->IsGeometryEditorModeActive() (false when the subsystem is absent). */
	virtual bool IsGeometryEditorModeActive() = 0;

	/** FEditorDelegates::OnDollyPerspectiveCamera.Broadcast(Drag, ViewIndex). */
	virtual void BroadcastDollyPerspectiveCamera(const FVector& Drag, int32 ViewIndex) = 0;

	/** GEditor->RedrawAllViewports() (no-op when GEditor is unavailable). */
	virtual void RedrawAllViewports() = 0;

	/** FAssetEdModes::EM_AssetDefault — the level editor's default asset-mode id. */
	virtual FName GetAssetDefaultModeID() const = 0;

	/** FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_SAVE). */
	virtual FString GetLastGenericSaveDirectory() const = 0;

	/** FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN). */
	virtual FString GetLastGenericOpenDirectory() const = 0;

	/** FEditorViewportCommands::Get().CurrentTRSSnapToggle (null when the commands are not registered). */
	virtual TSharedPtr<FUICommandInfo> GetViewportCurrentTRSSnapToggleCommand() const = 0;

	/** FEditorViewportCommands::Get().SurfaceSnapping (null when the commands are not registered). */
	virtual TSharedPtr<FUICommandInfo> GetViewportSurfaceSnappingCommand() const = 0;

	/** A new FStaticMeshComponentTargetFactory (UnrealEd-owned) for AddComponentTargetFactory(). */
	virtual TUniquePtr<FComponentTargetFactory> CreateStaticMeshComponentTargetFactory() const = 0;

	/** UActorElementEditorWorldInterface::StaticClass() (UnrealEd-owned typed-element world interface). */
	virtual UClass* GetActorElementEditorWorldInterfaceClass() const = 0;

	/** UComponentElementEditorWorldInterface::StaticClass() (UnrealEd-owned typed-element world interface). */
	virtual UClass* GetComponentElementEditorWorldInterfaceClass() const = 0;

	// --- Global GLevelEditorModeTools() widget-mode verbs ---

	/** GLevelEditorModeTools().GetWidgetMode(). */
	virtual UE::Widget::EWidgetMode GetLevelEditorWidgetMode() const = 0;

	/** GLevelEditorModeTools().SetWidgetMode(InWidgetMode). */
	virtual void SetLevelEditorWidgetMode(UE::Widget::EWidgetMode InWidgetMode) = 0;

	/**
	 * GEditor->GetEditorSubsystemBase(SubsystemClass). SubsystemClass is a UEditorSubsystem subclass;
	 * UEditorSubsystem lives in the EditorSubsystem module, so it is expressed through its Engine-side
	 * base USubsystem. Callers Cast the result.
	 */
	virtual USubsystem* GetEditorSubsystem(TSubclassOf<USubsystem> SubsystemClass) const = 0;

	// --- InteractiveToolsContext hierarchy access (UnrealEd-owned UModeManager/UEditorInteractiveToolsContext) ---

	/**
	 * Forwards to UModeManagerInteractiveToolsContext::GetFocusedViewportClient() on ToolsContext (that
	 * method falls back to the ToolManager's IToolsContextQueriesAPI focused viewport when the mode
	 * manager has none); nullptr when ToolsContext is not a mode-manager context.
	 */
	virtual FEditorViewportClientBase* GetFocusedViewportClient(const UInteractiveToolsContext* ToolsContext) const = 0;

	/**
	 * UEditorInteractiveToolsContext::GetParentEditorModeManager() on ToolsContext, as its module-clean
	 * interaction surface; nullptr when ToolsContext is not an editor tools context.
	 */
	virtual IEditorModeInteractionContext* GetParentModeManager(const UInteractiveToolsContext* ToolsContext) const = 0;

	// --- Mode-manager interaction contexts ---

	/**
	 * ModeTools as its module-clean interaction surface. FEditorModeTools stays opaque here; the upcast
	 * happens UnrealEd-side where the type is complete (for mode managers handed out by opaque editor
	 * API such as IToolkitHost::GetEditorModeManager()).
	 */
	virtual IEditorModeInteractionContext* GetModeInteractionContext(FEditorModeTools* ModeTools) const = 0;

	/** &GLevelEditorModeTools() as the module-clean interaction surface. */
	virtual IEditorModeInteractionContext* GetLevelEditorModeContext() const = 0;

	// --- GEditor viewport-client lists ---

	/** GEditor != nullptr. */
	virtual bool IsEditorAvailable() const = 0;

	/** GEditor->GetAllViewportClients(), copied out base-typed. */
	virtual TArray<FEditorViewportClientBase*> GetAllViewportClients() const = 0;

	/** GEditor->GetLevelViewportClients(), copied out base-typed. */
	virtual TArray<FEditorViewportClientBase*> GetLevelViewportClients() const = 0;

	/** GEditor->OnViewportClientListChanged().AddLambda(Callback). */
	virtual FDelegateHandle RegisterViewportClientListChangedHandler(TFunction<void()> Callback) = 0;

	/** GEditor->OnViewportClientListChanged().Remove(Handle) (ensures GEditor like the original unbind sites). */
	virtual void UnregisterViewportClientListChangedHandler(FDelegateHandle Handle) = 0;

	/** GEditor->OnLevelViewportClientListChanged().AddLambda(Callback). */
	virtual FDelegateHandle RegisterLevelViewportClientListChangedHandler(TFunction<void()> Callback) = 0;

	/** GEditor->OnLevelViewportClientListChanged().Remove(Handle) (ensures GEditor like the original unbind sites). */
	virtual void UnregisterLevelViewportClientListChangedHandler(FDelegateHandle Handle) = 0;

	static EDITORINTERACTIVETOOLSFRAMEWORK_API void Set(IEditorInteractionEditorAccess* InAccess);
	static EDITORINTERACTIVETOOLSFRAMEWORK_API IEditorInteractionEditorAccess* Get();

	/** As Get(), but asserts the access has been registered. For call sites whose original editor-global access was unguarded. */
	static EDITORINTERACTIVETOOLSFRAMEWORK_API IEditorInteractionEditorAccess* GetChecked();
};

#endif // WITH_EDITOR
