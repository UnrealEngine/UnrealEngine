// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

#include "BaseBehaviors/KeyAsModifierInputBehavior.h"
#include "ContextObjectStore.h"
#include "EditorGizmos/EditorTransformGizmo.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UnrealClient.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteraction.h"

namespace UE::Editor::ViewportInteractions
{
// CVar initializer
static int32 UseITFViewportInteractions = 0;
static FAutoConsoleVariableRef CVarEnableITFViewportInteractions(
	TEXT("ViewportInteractions.EnableITFInteractions"),
	UseITFViewportInteractions,
	TEXT("Are ITF Viewport Interactions enabled?"),
	FConsoleVariableDelegate::CreateLambda(
		[](const IConsoleVariable* InVariable)
		{
			ToggleEditorViewportInteractions(UseITFViewportInteractions == 1);
		}
	)
);

// CVar initializer
static int32 VerboseITFViewportInteractions = 0;
static FAutoConsoleVariableRef CVarEnableVerboseITFViewportInteractions(
	TEXT("ViewportInteractions.Verbose"),
	VerboseITFViewportInteractions,
	TEXT("Enables verbose logging for ITF Viewport Interactions"),
	FConsoleVariableDelegate::CreateLambda(
		[](const IConsoleVariable* InVariable)
		{
		}
	)
);
	
TAutoConsoleVariable<int32> CVarMouseRestoration(
	TEXT("ViewportInteractions.MouseRestoration"),
	1,
	TEXT("Set how the viewport handles the mouse when the cursor stops being invisible\n")
	TEXT("	0 - Do nothing\n")
	TEXT("	1 - Reset to initial position (default)\n")
	TEXT("	2 - Reset to initial position if outside the viewport\n")	
);

bool UseEditorViewportInteractions()
{
	return UseITFViewportInteractions == 1;
}

bool IsVerbose()
{
	return VerboseITFViewportInteractions == 1;
}

void ToggleEditorViewportInteractions(bool bInEnable)
{
	UseITFViewportInteractions = bInEnable;
	if (UseITFViewportInteractions)
	{
		OnEditorViewportInteractionsActivated().Broadcast();
	}
	else
	{
		OnEditorViewportInteractionsDeactivated().Broadcast();
	}
}

FOnEditorViewportInteractionsToggleDelegate& OnEditorViewportInteractionsActivated()
{
	static FOnEditorViewportInteractionsToggleDelegate OnViewportInteractionsActivated;
	return OnViewportInteractionsActivated;
}

FOnEditorViewportInteractionsToggleDelegate& OnEditorViewportInteractionsDeactivated()
{
	static FOnEditorViewportInteractionsToggleDelegate OnViewportInteractionsDeactivated;
	return OnViewportInteractionsDeactivated;
}

bool CommandMatchesKey(const TSharedPtr<FUICommandInfo>& InCommandInfo, const FKey& InKeyID)
{
	for (int32 i = 0; i < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++i)
	{
		EMultipleKeyBindingIndex ChordIndex = static_cast<EMultipleKeyBindingIndex>(i);
		if (InCommandInfo->GetActiveChord(ChordIndex)->Key == InKeyID)
		{
			return true;
		}
	}

	return false;
}

void LOG(const TCHAR* InMessage)
{
	if (IsVerbose())
	{
		UE_LOG(LogTemp, Log, TEXT("%s"), InMessage);
	}
}

static constexpr int MODIFIERS_PRIORITY = VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY;

} // namespace UE::Editor::ViewportInteractions

UToolsContextCursorAPI* GetCursorAPI(const FEditorViewportClient* InViewportClient)
{
	if (InViewportClient)
	{
		if (FEditorModeTools* ModeTools = InViewportClient->GetModeTools())
		{
			if (const UModeManagerInteractiveToolsContext* const InteractiveToolsContext = ModeTools->GetInteractiveToolsContext())
			{
				if (const UContextObjectStore* const ContextObjectStore = InteractiveToolsContext->ContextObjectStore)
				{
					return ContextObjectStore->FindContext<UToolsContextCursorAPI>();
				}
			}
		}
	}

	return nullptr;
}

void UViewportInteractionsBehaviorSource::OnUpdateModifierState(int InModifierID, bool bInIsOn)
{
	if (InModifierID == UE::Editor::ViewportInteractions::ShiftKeyMod)
	{
		SetShiftKeyState(bInIsOn);
	}
	else if (InModifierID == UE::Editor::ViewportInteractions::CtrlKeyMod)
	{
		SetCtrlKeyState(bInIsOn);
	}
	else if (InModifierID == UE::Editor::ViewportInteractions::AltKeyMod)
	{
		SetAltKeyState(bInIsOn);
	}
	else if (InModifierID == UE::Editor::ViewportInteractions::LeftMouseButtonMod)
	{
		bIsLeftMouseButtonDown = bInIsOn;
	}
	else if (InModifierID == UE::Editor::ViewportInteractions::MiddleMouseButtonMod)
	{
		bIsMiddleMouseButtonDown = bInIsOn;
	}
	else if (InModifierID == UE::Editor::ViewportInteractions::RightMouseButtonMod)
	{
		bIsRightMouseButtonDown = bInIsOn;
	}
}

void UViewportInteractionsBehaviorSource::OnForceEndCapture()
{
	// We reset modifiers only if editor has lost focus
	if (!FApp::HasFocus())
	{
		SetShiftKeyState(false);
		SetCtrlKeyState(false);
		SetAltKeyState(false);
	}

	bIsLeftMouseButtonDown = false;
	bIsMiddleMouseButtonDown = false;
	bIsRightMouseButtonDown = false;

	SetIsMouseLooking(false);
}

void UViewportInteractionsBehaviorSource::Initialize(const UEditorInteractiveToolsContext* InInteractiveToolsContext)
{
	if (!InInteractiveToolsContext)
	{
		return;
	}

	EditorInteractiveToolsContextWeak = InInteractiveToolsContext;

	BehaviorSet = NewObject<UInputBehaviorSet>();

	// Modifiers handling, directly from "this"
	{
		UKeyAsModifierInputBehavior* KeyAsModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyAsModifierInputBehavior->Initialize(
			this, UE::Editor::ViewportInteractions::ShiftKeyMod, FInputDeviceState::IsShiftKeyDown
		);
		KeyAsModifierInputBehavior->Initialize(
			this, UE::Editor::ViewportInteractions::CtrlKeyMod, FInputDeviceState::IsCtrlKeyDown
		);
		KeyAsModifierInputBehavior->Initialize(
			this, UE::Editor::ViewportInteractions::AltKeyMod, FInputDeviceState::IsAltKeyDown
		);
		KeyAsModifierInputBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MODIFIERS_PRIORITY);
		CoreBehaviors.Add(KeyAsModifierInputBehavior);

		UMouseButtonAsModifierInputBehavior* MouseButtonAsModifierInputBehavior =
			NewObject<UMouseButtonAsModifierInputBehavior>();
		MouseButtonAsModifierInputBehavior->Initialize(
			this,
			UE::Editor::ViewportInteractions::LeftMouseButtonMod,
			[](const FInputDeviceState& InputState)
			{
				return InputState.Mouse.Left.bDown || InputState.Mouse.Left.bPressed;
			}
		);
		MouseButtonAsModifierInputBehavior->Initialize(
			this,
			UE::Editor::ViewportInteractions::MiddleMouseButtonMod,
			[](const FInputDeviceState& InputState)
			{
				return InputState.Mouse.Middle.bDown || InputState.Mouse.Middle.bPressed;
			}
		);
		MouseButtonAsModifierInputBehavior->Initialize(
			this,
			UE::Editor::ViewportInteractions::RightMouseButtonMod,
			[](const FInputDeviceState& InputState)
			{
				return InputState.Mouse.Right.bDown || InputState.Mouse.Right.bPressed;
			}
		);
		MouseButtonAsModifierInputBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MODIFIERS_PRIORITY);
		CoreBehaviors.Add(MouseButtonAsModifierInputBehavior);
	}

	Reset();
}

void UViewportInteractionsBehaviorSource::RegisterBehaviorSources()
{
	DeregisterBehaviorSources();

	if (const UEditorInteractiveToolsContext* InteractiveToolsContext = EditorInteractiveToolsContextWeak.Get())
	{
		if (UInputRouter* InputRouter = InteractiveToolsContext->InputRouter)
		{
			InputRouter->RegisterSource(this);
		}

		// Gizmos delegates
		{
			if (UInteractiveToolManager* ToolManager = InteractiveToolsContext->ToolManager)
			{
				// Trying to gather Transform gizmo
				if (UInteractiveGizmoManager* PairedGizmoManager = ToolManager->GetPairedGizmoManager())
				{
					const TArray<UInteractiveGizmo*> Gizmos =
						PairedGizmoManager->FindAllGizmosOfType("EditorTransformGizmoBuilder");

					if (!Gizmos.IsEmpty())
					{
						TransformGizmo = Cast<UEditorTransformGizmo>(Gizmos[0]);
						RegisterProxyDelegates();
					}
				}

				// If not available yet, register to creation delegate so we can setup as soon as it exists
				if (!TransformGizmo)
				{
					// If New TRS Gizmos are not enabled, we need to be able to know as soon as they are enabled
					// This allows to retrieve the Transform Gizmo, from which we register to drag Begin and End delegates
					if (UContextObjectStore* ContextStore = ToolManager->GetContextObjectStore())
					{
						if (UEditorTransformGizmoContextObject* ContextObject =
								ContextStore->FindContext<UEditorTransformGizmoContextObject>())
						{
							ContextObject->OnGizmoCreatedDelegate().AddUObject(
								this, &UViewportInteractionsBehaviorSource::OnGizmoCreatedDelegate
							);
						}
					}
				}
			}
		}
	}
}

void UViewportInteractionsBehaviorSource::DeregisterBehaviorSources()
{
	if (const UEditorInteractiveToolsContext* InteractiveToolsContext = EditorInteractiveToolsContextWeak.Get())
	{
		if (UInputRouter* InputRouter = InteractiveToolsContext->InputRouter)
		{
			InputRouter->DeregisterSource(this);
		}

		DeregisterProxyDelegates();
	}
}

void UViewportInteractionsBehaviorSource::Tick(float InDeltaTime) const
{
	for (const TPair<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* Interaction = Pair.Value)
		{
			Interaction->Tick(InDeltaTime);
		}
	}
}

void UViewportInteractionsBehaviorSource::RenderTools(
	FViewportClient* InViewportClient, const FSceneView* InSceneView, FCanvas* InCanvas
) const
{
	const FViewportClient* Focused = GetEditorViewportClient();
	const FViewportClient* Hovered = GetHoveredEditorViewportClient();

	EViewInteractionState InteractionState = EViewInteractionState::None;
	if (InViewportClient == Focused)
	{
		InteractionState = EViewInteractionState::Focused;
	}
	else if (InViewportClient == Hovered)
	{
		InteractionState = EViewInteractionState::Hovered;
	}

	for (const TPair<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* Interaction = Pair.Value)
		{
			Interaction->Render(InSceneView, InCanvas, InteractionState);
		}
	}
}

void UViewportInteractionsBehaviorSource::AddInteractions(const TArray<const UClass*>& InInteractions, bool bInReregister)
{
	for (const UClass* InteractionClass : InInteractions)
	{
		AddInteraction(InteractionClass);
	}

	if (bInReregister)
	{
		// Refreshing registered behaviors
		RegisterBehaviorSources();
	}
}

UViewportInteraction* UViewportInteractionsBehaviorSource::AddInteraction(const UClass* InInteractionClass, bool bInReregister)
{
	if (!BehaviorSet && EditorInteractiveToolsContextWeak.IsValid())
	{
		Initialize(EditorInteractiveToolsContextWeak.Get());
	}

	// Make sure the required interaction should be added
	{
		const UViewportInteraction* DefaultInteraction = GetDefault<UViewportInteraction>(InInteractionClass);

		if (ViewportInteractions.Contains(DefaultInteraction->GetInteractionName()))
		{
			UE_LOG(LogTemp, Warning, TEXT("Viewport Interactions: %s interaction has already been added."), *DefaultInteraction->GetInteractionName().ToString());
			return nullptr;
		}

		if (const FEditorModeTools* ModeTools = GetModeTools())
		{
			if (!DefaultInteraction->IsCurrentModeSupported(ModeTools))
			{
				// Current mode does not support this interaction: skip it
				return nullptr;
			}
		}

		if (UnsupportedInteractions.Contains(DefaultInteraction->GetInteractionName()))
		{
			return nullptr;
		}
	}

	UViewportInteraction* Interaction = NewObject<UViewportInteraction>(GetTransientPackage(), InInteractionClass);

	Interaction->Initialize(this);

	UE::Editor::ViewportInteractions::LOG(*FString::Printf(TEXT("Initializing Viewport Interaction \"%s\""), *InInteractionClass->GetName()));
	ViewportInteractions.Add(Interaction->GetInteractionName(), Interaction);
	
	for (const FName& GroupName : Interaction->GetInteractionGroups())
	{
		FViewportInteractionGroup& Group = ViewportInteractionGroups.FindOrAdd(GroupName);
		Group.Interactions.Add(Interaction);
	}

	for (UInputBehavior* const InputBehavior : Interaction->GetInputBehaviors())
	{
		BehaviorSet->Add(InputBehavior, Interaction);
	}

	if (bInReregister)
	{
		// Refreshing registered behaviors
		RegisterBehaviorSources();
	}

	return Interaction;
}

UViewportInteraction* UViewportInteractionsBehaviorSource::FindInteraction(const UClass* InInteractionClass) const
{
	for (const TPair<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (Pair.Value->IsA(InInteractionClass))
		{
			return Pair.Value;
		}
	}
	return nullptr;
}

UViewportInteraction* UViewportInteractionsBehaviorSource::FindInteraction(const FName& InName) const
{
	return ViewportInteractions.FindRef(InName);
}

bool UViewportInteractionsBehaviorSource::IsAnyInteractionInGroupEnabled(const FName& InName) const
{
	if (const FViewportInteractionGroup* Group = ViewportInteractionGroups.Find(InName))
	{
		for (const UViewportInteraction* Interaction : Group->Interactions)
		{
			if (Interaction->IsEnabled())
			{
				return true;
			}
		}
	}
	return false;
}

bool UViewportInteractionsBehaviorSource::IsAnyInteractionInGroupActive(const FName& InName) const
{
	if (const FViewportInteractionGroup* Group = ViewportInteractionGroups.Find(InName))
	{
		for (const UViewportInteraction* Interaction : Group->Interactions)
		{
			if (Interaction->IsActive())
			{
				return true;
			}
		}
	}
	return false;
}

void UViewportInteractionsBehaviorSource::RemoveInteraction(const FName InInteractionName, bool bInReregister)
{
	if (UViewportInteraction* Interaction = ViewportInteractions.FindRef(InInteractionName))
	{
		UE::Editor::ViewportInteractions::LOG(*FString::Printf(TEXT("Removing Viewport Interaction \"%s\""), *Interaction->GetInteractionName().ToString()));

		ViewportInteractions.Remove(Interaction->GetInteractionName());
		
		for (const FName& GroupName : Interaction->GetInteractionGroups())
		{
			if (FViewportInteractionGroup* Group = ViewportInteractionGroups.Find(GroupName))
			{
				Group->Interactions.Remove(Interaction);
			}
		}
		
		Interaction->Shutdown();

		BehaviorSet->RemoveBySource(Interaction);

		if (bInReregister)
		{
			// Refreshing registered behaviors
			RegisterBehaviorSources();
		}
	}
}

void UViewportInteractionsBehaviorSource::Reset()
{
	DeregisterProxyDelegates();
	DeregisterBehaviorSources();
	BehaviorSet->RemoveAll();

	// We are about to reset interactions list, but they might be garbage collected later.
	// We need to make sure they are properly cleaned up, e.g. in case they are listening to some delegates
	for (const TTuple<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* const Interaction = Pair.Value)
		{
			Interaction->Shutdown();
		}
	}

	ViewportInteractions.Reset();
	ViewportInteractionGroups.Reset();
	
	for (const TObjectPtr<UInputBehavior>& Behavior : CoreBehaviors)
	{
		BehaviorSet->Add(Behavior.Get(), this);
	}
}

void UViewportInteractionsBehaviorSource::SetMouseCursorOverride(EMouseCursor::Type InMouseCursor)
{
	CursorOverride = InMouseCursor;

	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		if (UToolsContextCursorAPI* ToolsContextCursorAPI =  GetCursorAPI(EditorViewportClient))
		{
			ToolsContextCursorAPI->SetCursorOverride(CursorOverride);
		}

		// In case we hide the cursor, we show it back where it was when clearing the override
		if (InMouseCursor == EMouseCursor::None)
		{
			EditorViewportClient->Viewport->GetMousePos(HiddenCursorPosition);
		}
	}
}

void UViewportInteractionsBehaviorSource::ClearMouseCursorOverride()
{
	const bool bResetMousePos = CursorOverride == EMouseCursor::None;
	CursorOverride = EMouseCursor::Default;

	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		if (UToolsContextCursorAPI* ToolsContextCursorAPI =  GetCursorAPI(EditorViewportClient))
		{
			ToolsContextCursorAPI->ClearCursorOverride();
		}

		if (bResetMousePos)
		{
			const int32 Mode = UE::Editor::ViewportInteractions::CVarMouseRestoration.GetValueOnAnyThread();
			switch (Mode)
			{
			case 1: // Reset the mouse back to its original position (parity with legacy)
				EditorViewportClient->Viewport->SetMouse(HiddenCursorPosition.X, HiddenCursorPosition.Y);
				break;
			case 2: // Reset the mouse to original position only when the mouse is no longer within the viewport
			{
				FIntPoint CurrentMousePosition;
				EditorViewportClient->Viewport->GetMousePos(CurrentMousePosition);
		
				FIntPoint Size = EditorViewportClient->Viewport->GetSizeXY();
		
				if (CurrentMousePosition.X < 0 || CurrentMousePosition.X > Size.X
					|| CurrentMousePosition.Y < 0 || CurrentMousePosition.Y > Size.Y)
				{
					EditorViewportClient->Viewport->SetMouse(HiddenCursorPosition.X, HiddenCursorPosition.Y);				
				}
				break;
			}
			default:
				break;
			}
		}
	}
}

bool UViewportInteractionsBehaviorSource::IsMouseLooking() const
{
	if (FSlateApplication::Get().IsUsingTrackpad())
	{
		return true;
	}

	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		return EditorViewportClient->GetViewportNavigationHelper()->bIsMouseLooking;
	}

	return false;
}

void UViewportInteractionsBehaviorSource::SetIsMouseLooking(bool bInIsLooking)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		if (bInIsLooking)
		{
			SetMouseCursorOverride(CursorOverride);
		}
		else
		{
			bCameraHasMoved = false;
			ClearMouseCursorOverride();
		}

		EditorViewportClient->GetViewportNavigationHelper()->bIsMouseLooking = bInIsLooking;
	}

	OnMouseLookingStateChanged().Broadcast(bInIsLooking);
}

void UViewportInteractionsBehaviorSource::SetCameraHasMoved(bool bInHasMoved)
{
	bCameraHasMoved = bInHasMoved;
}

FEditorModeTools* UViewportInteractionsBehaviorSource::GetModeTools() const
{
	if (const UEditorInteractiveToolsContext* const InteractiveToolsContext = EditorInteractiveToolsContextWeak.Get())
	{
		return InteractiveToolsContext->GetParentEditorModeManager();
	}
	return nullptr;
}

FEditorViewportClient* UViewportInteractionsBehaviorSource::GetEditorViewportClient() const
{
	FEditorViewportClient* EditorViewportClient = nullptr;

	if (const UEditorInteractiveToolsContext* const InteractiveToolsContext = EditorInteractiveToolsContextWeak.Get())
	{
		if (const FEditorModeTools* const ModeManager = InteractiveToolsContext->GetParentEditorModeManager())
		{
			EditorViewportClient = ModeManager->GetFocusedViewportClient();
		}

		if (!EditorViewportClient)
		{
			if (UInteractiveToolManager* const ToolManager = InteractiveToolsContext->ToolManager)
			{
				if (const IToolsContextQueriesAPI* const ContextQueriesAPI = ToolManager->GetContextQueriesAPI())
				{
					if (const FViewport* const Viewport = ContextQueriesAPI->GetFocusedViewport())
					{
						EditorViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());
					}
				}
			}
		}
	}

	return EditorViewportClient;
}

FEditorViewportClient* UViewportInteractionsBehaviorSource::GetHoveredEditorViewportClient() const
{
	FEditorViewportClient* EditorViewportClient = nullptr;

	if (const UEditorInteractiveToolsContext* const InteractiveToolsContext = EditorInteractiveToolsContextWeak.Get())
	{
		if (const FEditorModeTools* const ModeManager = InteractiveToolsContext->GetParentEditorModeManager())
		{
			EditorViewportClient = ModeManager->GetHoveredViewportClient();
		}

		if (!EditorViewportClient)
		{
			if (UInteractiveToolManager* const ToolManager = InteractiveToolsContext->ToolManager)
			{
				if (const IToolsContextQueriesAPI* const ContextQueriesAPI = ToolManager->GetContextQueriesAPI())
				{
					if (const FViewport* const Viewport = ContextQueriesAPI->GetHoveredViewport())
					{
						EditorViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());
					}
				}
			}
		}
	}

	return EditorViewportClient;
}

void UViewportInteractionsBehaviorSource::SetUnsupportedViewportInteractions(const TArray<FName>& InUnsupportedInteractions)
{
	UnsupportedInteractions = InUnsupportedInteractions;
}

void UViewportInteractionsBehaviorSource::SetAltKeyState(bool bInDown)
{
	bIsAltDown = bInDown;
	OnAltKeyStateChangedDelegate.Broadcast(bIsAltDown);
}

void UViewportInteractionsBehaviorSource::SetCtrlKeyState(bool bInDown)
{
	bIsCtrlDown = bInDown;
	OnCtrlKeyStateChangedDelegate.Broadcast(bIsCtrlDown);
}

void UViewportInteractionsBehaviorSource::SetShiftKeyState(bool bInDown)
{
	bIsShiftDown = bInDown;
	OnShiftKeyStateChangedDelegate.Broadcast(bIsShiftDown);
}

void UViewportInteractionsBehaviorSource::RegisterProxyDelegates()
{
	if (TransformGizmo)
	{
		// Register Proxy Delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			TransformProxy->OnBeginTransformEdit.AddUObject(this, &UViewportInteractionsBehaviorSource::OnGizmoMovementBegin);
			TransformProxy->OnTransformChanged.AddUObject(this, &UViewportInteractionsBehaviorSource::OnGizmoTransformChanged);
			TransformProxy->OnEndTransformEdit.AddUObject(this, &UViewportInteractionsBehaviorSource::OnGizmoMovementEnd);
		}
	}
}

void UViewportInteractionsBehaviorSource::DeregisterProxyDelegates()
{
	if (TransformGizmo)
	{
		// Unregister Proxy delegates
		if (TObjectPtr<UTransformProxy> TransformProxy = TransformGizmo->ActiveTarget)
		{
			TransformProxy->OnBeginTransformEdit.RemoveAll(this);
			TransformProxy->OnTransformChanged.RemoveAll(this);
			TransformProxy->OnEndTransformEdit.RemoveAll(this);
		}

		TransformGizmo = nullptr;
	}

	if (TStrongObjectPtr<const UEditorInteractiveToolsContext> InteractiveToolsContext = EditorInteractiveToolsContextWeak.Pin())
	{
		if (UInteractiveToolManager* ToolManager = InteractiveToolsContext->ToolManager)
		{
			if (UContextObjectStore* ContextStore = ToolManager->GetContextObjectStore())
			{
				if (UEditorTransformGizmoContextObject* ContextObject = ContextStore->FindContext<UEditorTransformGizmoContextObject>())
				{
					ContextObject->OnGizmoCreatedDelegate().RemoveAll(this);
				}
			}
		}
	}
}

void UViewportInteractionsBehaviorSource::OnGizmoCreatedDelegate(UTransformGizmo* InTransformGizmo)
{
	if (!TransformGizmo)
	{
		TransformGizmo = Cast<UEditorTransformGizmo>(InTransformGizmo);

		RegisterProxyDelegates();
	}
}

void UViewportInteractionsBehaviorSource::OnGizmoMovementBegin(UTransformProxy* InTransformProxy)
{
	bGizmoDragging = true;

	for (const TTuple<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* const Interaction = Pair.Value)
		{
			Interaction->OnGizmoMovementBegin(InTransformProxy);
		}
	}
}

void UViewportInteractionsBehaviorSource::OnGizmoTransformChanged(
	UTransformProxy* InTransformProxy, UE::Math::TTransform<double> InTransform
)
{
	for (const TTuple<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* const Interaction = Pair.Value)
		{
			Interaction->OnGizmoTransformChanged(InTransformProxy, InTransform);
		}
	}
}

void UViewportInteractionsBehaviorSource::OnGizmoMovementEnd(UTransformProxy* InTransformProxy)
{
	bGizmoDragging = false;

	for (const TTuple<FName, TObjectPtr<UViewportInteraction>>& Pair : ViewportInteractions)
	{
		if (UViewportInteraction* const Interaction = Pair.Value)
		{
			Interaction->OnGizmoMovementEnd(InTransformProxy);
		}
	}
}
