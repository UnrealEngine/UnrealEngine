// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/GameplayDebuggerSubsystem.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/DebugCameraController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayDebuggerCategory.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "GameplayDebuggerConfig.h"
#include "GameplayDebuggerExtension.h"
#include "GameplayDebuggerLocalController.h"
#include "GameplayDebuggerMarkup.h"
#include "GameplayDebuggerPlayerManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "SceneInterface.h"
#include "SceneView.h"
#if WITH_EDITOR
#include "LevelEditorViewport.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayDebuggerSubsystem)

#if WITH_GAMEPLAY_DEBUGGER_MENU
namespace UE::GameplayDebugger::Private
{
	/** Drives UGameplayDebuggerLocalController the way its input bindings and gdt.* console commands do. */
	struct FGameplayDebuggerScriptAccess
	{
		/**
		 * Finds the debugger Player (or the first local player) sees in World, without spawning anything.
		 * Returns null with the reason when there is none.
		 * A world without a world context (preview, inactive) is unavailable rather than asserted on.
		 */
		static UGameplayDebuggerLocalController* ResolveController(UWorld* World, APlayerController* Player, FString& OutReason)
		{
			if (!World)
			{
				OutReason = TEXT("This Gameplay Debugger subsystem belongs to no world; get one with unreal.get_world_subsystem");
				return nullptr;
			}
			if (!GEngine || !GEngine->GetWorldContextFromWorld(World))
			{
				OutReason = FString::Printf(TEXT("World '%s' has no world context, so no player can have a Gameplay Debugger in it")
					, *World->GetName());
				return nullptr;
			}
			if (Player)
			{
				if (Player->GetWorld() != World)
				{
					OutReason = FString::Printf(TEXT("Player '%s' is in world '%s', this subsystem in '%s'"), *Player->GetName()
						, *GetPathNameSafe(Player->GetWorld()), *World->GetPathName());
					return nullptr;
				}
				if (!Player->IsLocalController())
				{
					OutReason = FString::Printf(TEXT("Player '%s' is not a local player here; ")
						TEXT("a Gameplay Debugger drives the HUD of a local player only"), *Player->GetName());
					return nullptr;
				}
			}

			const auto NoLocalPlayerReason = [World]()
			{
				return FString::Printf(TEXT("World '%s' has no local player with a Gameplay Debugger yet; dedicated servers have none, ")
					TEXT("and a client gets its debugger shortly after joining"), *World->GetName());
			};
			AGameplayDebuggerPlayerManager* Manager = AGameplayDebuggerPlayerManager::FindCurrent(World);
			if (!Manager)
			{
				OutReason = NoLocalPlayerReason();
				return nullptr;
			}

			UGameplayDebuggerLocalController* Controller = nullptr;
			if (APlayerController* LocalPC = Player ? Player : GEngine->GetFirstLocalPlayerController(World))
			{
				// the Spectator extension switches the local player to a debug camera; the debugger stays owned by the original controller
				const ADebugCameraController* DebugCamera = Cast<ADebugCameraController>(LocalPC);
				if (DebugCamera && DebugCamera->OriginalControllerRef)
				{
					LocalPC = DebugCamera->OriginalControllerRef;
				}
				Controller = Manager->GetLocalController(*LocalPC);
			}
#if WITH_EDITOR
			else if (!World->IsGameWorld())
			{
				Controller = Manager->GetEditorController();
				if (!Controller)
				{
					// the setting is read when the manager initializes, so turning it on afterwards changes nothing until the map reloads
					OutReason = GetDefault<UGameplayDebuggerUserSettings>()->bEnableGameplayDebuggerInEditor
						? FString::Printf(TEXT("World '%s' has no Gameplay Debugger: Enable Gameplay Debugger In Editor was turned on after ")
							TEXT("this map was loaded; reload the map"), *World->GetName())
						: FString::Printf(TEXT("World '%s' has no Gameplay Debugger: enable Editor Preferences > Gameplay Debugger > ")
							TEXT("Enable Gameplay Debugger In Editor, then reload the map"), *World->GetName());
					return nullptr;
				}
			}
#endif // WITH_EDITOR

			if (!Controller || !Controller->GetCachedReplicator())
			{
				OutReason = NoLocalPlayerReason();
				return nullptr;
			}
			OutReason.Reset();
			return Controller;
		}

		/** ResolveController for readers: raises the reason and returns null. */
		static UGameplayDebuggerLocalController* FindController(UWorld* World, APlayerController* Player = nullptr)
		{
			FString Reason;
			UGameplayDebuggerLocalController* Controller = ResolveController(World, Player, Reason);
			if (!Controller)
			{
				UKismetSystemLibrary::RaiseScriptError(Reason + TEXT("."));
			}
			return Controller;
		}

		/**
		 * Under an FEditorScriptExecutionGuard with the default ForceLocal policy,
		 * AActor::GetFunctionCallspace runs the replicator's Server* RPCs locally, recursing into the setter that sent them.
		 * ForceLocal is the policy of any script host that does not opt into AllowNetCallspace.
		 * Python opts in.
		 * Debugger state changes are made inside this scope, which clears the guard,
		 * so they reach the server as the user's input does, whatever the host's policy.
		 */
		using FRouteRPCsToServer = TGuardValue<bool>;
		static FRouteRPCsToServer RouteRPCsToServer()
		{
			return FRouteRPCsToServer(GAllowActorScriptExecutionInEditor, false);
		}

		/** The local on state, or in Simulate the replicator's, which a Simulate session enables without a toggle. */
		static bool IsActive(const UGameplayDebuggerLocalController& Controller)
		{
			const AGameplayDebuggerCategoryReplicator* Replicator = Controller.GetCachedReplicator();
			return Controller.IsLocallyEnabled() || (FGameplayDebuggerAddonBase::IsSimulateInEditor() && Replicator && Replicator->IsEnabled());
		}

		/** Why a toggle to bActive cannot be made now, or empty when it can (or is already the state). */
		static FString GetActivationRefusal(const UGameplayDebuggerLocalController& Controller, const bool bActive)
		{
			if (IsActive(Controller) == bActive)
			{
				return FString();
			}
			// ToggleActivation flips from the replicated IsEnabled, which on a client lags a toggle still on its way to the server;
			// Simulate has no client, and its replicator starts enabled without the local flag
			if (!FGameplayDebuggerAddonBase::IsSimulateInEditor() && Controller.IsLocallyEnabled() != Controller.GetCachedReplicator()->IsEnabled())
			{
				return TEXT("The previous Gameplay Debugger toggle has not reached the server yet; wait for its result");
			}
			// while the activation key is down, ToggleActivation cancels the press, and the key release then toggles again
			if (Controller.IsActivationKeyHeld())
			{
				return TEXT("The user is holding the Gameplay Debugger activation key to pick an actor; retry once it is released");
			}
			return FString();
		}

		/**
		 * Toggles to bActive after GetActivationRefusal passed.
		 * Returns the actor the activation selected, for the caller's request record.
		 */
		static AActor* SetActive(UGameplayDebuggerLocalController& Controller, const bool bActive)
		{
			if (IsActive(Controller) == bActive)
			{
				return nullptr;
			}

			{
				const FRouteRPCsToServer RPCScope = RouteRPCsToServer();
				Controller.ToggleActivation();
			}

			// activation selects an actor through the same replicator path SetDebugActor uses
			AActor* SelectedActor = nullptr;
			if (bActive)
			{
				AGameplayDebuggerCategoryReplicator& Replicator = GetReplicator(Controller);
				APlayerController* OwnerPC = Replicator.GetReplicationOwner();
				SelectedActor = Controller.GetMutableDebugActorCandidate();
				if (!SelectedActor && OwnerPC && OwnerPC->Player)
				{
					SelectedActor = ToRawPtr(OwnerPC->GetPawn());
				}
				CollectIfAuthority(Replicator);
			}
			return SelectedActor;
		}

		static int32 GetActiveRow(const UGameplayDebuggerLocalController& Controller)
		{
			return Controller.GetActiveRowIndex();
		}

		/**
		 * Shows RowIndex, range-checked by the caller.
		 * The HUD reads the row every draw.
		 */
		static void SetActiveRow(UGameplayDebuggerLocalController& Controller, const int32 RowIndex)
		{
			Controller.SetActiveRowIndex(RowIndex);
		}

		/**
		 * The pawn the activation key's pick would select now, or null.
		 * Nothing is sent.
		 */
		static AActor* FindActorInView(const UGameplayDebuggerLocalController& Controller)
		{
			return Controller.FindDebugActorCandidate();
		}

		/** Selects Picked (non-null) as the key's pick does (bSelectInEditor), keeping the controller's candidate cache in step. */
		static void SelectPicked(UGameplayDebuggerLocalController& Controller, AActor* Picked)
		{
			const FRouteRPCsToServer RPCScope = RouteRPCsToServer();
			Controller.SelectDebugActor(Picked);
		}

		static int32 GetNumCategoriesPerRow()
		{
			return UGameplayDebuggerLocalController::GetNumCategoriesPerRow();
		}

		static int32 GetNumRows(const UGameplayDebuggerLocalController& Controller)
		{
			return FMath::DivideAndRoundUp(Controller.GetNumCategorySlots(), UGameplayDebuggerLocalController::GetNumCategoriesPerRow());
		}

		/** The HUD slot CategoryId sits in, or INDEX_NONE when the category has no slot. */
		static int32 FindSlot(const UGameplayDebuggerLocalController& Controller, const int32 CategoryId)
		{
			return Controller.FindSlotIndex(CategoryId);
		}

		/** The label of the HUD slot at SlotIndex, or empty when SlotIndex is out of range. */
		static FString GetSlotName(const UGameplayDebuggerLocalController& Controller, const int32 SlotIndex)
		{
			return Controller.GetSlotName(SlotIndex);
		}

		static const AGameplayDebuggerCategoryReplicator& GetReplicator(const UGameplayDebuggerLocalController& Controller)
		{
			return *Controller.GetCachedReplicator();
		}

		static AGameplayDebuggerCategoryReplicator& GetReplicator(UGameplayDebuggerLocalController& Controller)
		{
			return *Controller.GetMutableCachedReplicator();
		}

		/**
		 * Authority collects on its next tick.
		 * Collecting now lets a snapshot taken right after a state change see current data.
		 */
		static void CollectIfAuthority(AGameplayDebuggerCategoryReplicator& Replicator)
		{
			if (Replicator.HasAuthority() && Replicator.IsEnabled())
			{
				Replicator.CollectCategoryData(/*bForce*/true);
			}
		}
	};

	FGameplayDebuggerInputHandlerDescription DescribeInputHandler(FGameplayDebuggerAddonBase& Addon, const int32 HandlerId)
	{
		const FGameplayDebuggerInputHandler& Handler = Addon.GetInputHandler(HandlerId);
		FGameplayDebuggerInputHandlerDescription Description;
		Description.Index = HandlerId;
		Description.Name = Handler.Name;
		Description.KeyName = Handler.KeyName;
		Description.bShift = Handler.Modifier.bShift;
		Description.bCtrl = Handler.Modifier.bCtrl;
		Description.bAlt = Handler.Modifier.bAlt;
		Description.bCmd = Handler.Modifier.bCmd;
		Description.Mode = Handler.Mode;
		Description.KeyDescription = Addon.GetInputHandlerDescription(HandlerId);
		return Description;
	}

	TArray<FGameplayDebuggerInputHandlerDescription> DescribeInputHandlers(FGameplayDebuggerAddonBase& Addon)
	{
		TArray<FGameplayDebuggerInputHandlerDescription> Descriptions;
		Descriptions.Reserve(Addon.GetNumInputHandlers());
		for (int32 HandlerId = 0; HandlerId < Addon.GetNumInputHandlers(); ++HandlerId)
		{
			Descriptions.Add(DescribeInputHandler(Addon, HandlerId));
		}
		return Descriptions;
	}

	/** The names NameAt gives for indices 0 to Num - 1, comma-separated. */
	FString JoinNames(const int32 Num, TFunctionRef<FName(int32)> NameAt)
	{
		TArray<FString> Names;
		Names.Reserve(Num);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Names.Add(NameAt(Index).ToString());
		}
		return FString::Join(Names, TEXT(", "));
	}

	/** @return The first index in 0 to Num - 1 for which NameAt gives Name, or INDEX_NONE. */
	int32 FindNameIndex(const int32 Num, TFunctionRef<FName(int32)> NameAt, const FName Name)
	{
		for (int32 Index = 0; Index < Num; ++Index)
		{
			if (NameAt(Index) == Name)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	FString JoinHandlerNames(FGameplayDebuggerAddonBase& Addon)
	{
		return JoinNames(Addon.GetNumInputHandlers(), [&Addon](const int32 HandlerId) { return Addon.GetInputHandler(HandlerId).Name; });
	}

	FName GetExtensionNameAt(const AGameplayDebuggerCategoryReplicator& Replicator, const int32 ExtensionId)
	{
		return Replicator.GetExtension(ExtensionId)->GetExtensionName();
	}

	int32 FindExtensionId(const AGameplayDebuggerCategoryReplicator& Replicator, const FName Name)
	{
		return FindNameIndex(Replicator.GetNumExtensions(), [&Replicator](const int32 Id) { return GetExtensionNameAt(Replicator, Id); }, Name);
	}

	FString JoinExtensionNames(const AGameplayDebuggerCategoryReplicator& Replicator)
	{
		return JoinNames(Replicator.GetNumExtensions(), [&Replicator](const int32 Id) { return GetExtensionNameAt(Replicator, Id); });
	}

	/**
	 * Whether Actor exists only on this client.
	 * The server resolves it from its net reference, so it would arrive there as null.
	 */
	bool IsClientOnlyActor(const AGameplayDebuggerCategoryReplicator& Replicator, const AActor* Actor)
	{
		return Actor && !Replicator.HasAuthority() && Actor->GetLocalRole() == ROLE_Authority && !Actor->IsNetStartupActor();
	}

	/**
	 * Completes a request's result.
	 * An object result receives Value, and a void result is marked complete.
	 */
	void CompleteResult(UAsyncFunctionResult& Result, UObject* Value)
	{
		if (UAsyncFunctionResultObject* ObjectResult = Cast<UAsyncFunctionResultObject>(&Result))
		{
			ObjectResult->SetValue(Value);
		}
		else
		{
			CastChecked<UAsyncFunctionResultVoid>(&Result)->SetCompleted();
		}
	}

	/** The server's refusal of a name-keyed input, in the requester's terms. */
	FString DescribeInputAckFailure(const EGameplayDebuggerInputAck Result, const FName Category, const FName Handler)
	{
		switch (Result)
		{
		case EGameplayDebuggerInputAck::UnknownCategory:
			return FString::Printf(TEXT("The server has no Gameplay Debugger category '%s'."), *Category.ToString());
		case EGameplayDebuggerInputAck::UnknownHandler:
			return FString::Printf(TEXT("The server's Gameplay Debugger category '%s' has no input handler '%s'.")
				, *Category.ToString(), *Handler.ToString());
		case EGameplayDebuggerInputAck::LocalHandler:
			return FString::Printf(TEXT("Input handler '%s' of Gameplay Debugger category '%s' is Local on the server, which did not run it.")
				, *Handler.ToString(), *Category.ToString());
		case EGameplayDebuggerInputAck::ToolDisabled:
			return FString(TEXT("The Gameplay Debugger was off on the server, which did not run the input."));
		case EGameplayDebuggerInputAck::ToolDisabledAfterRun:
			return FString(TEXT("The server ran the input, then the Gameplay Debugger was turned off before its effect was sent."));
		case EGameplayDebuggerInputAck::CategoryRemovedAfterRun:
			return FString::Printf(TEXT("The server ran the input, then Gameplay Debugger category '%s' was unregistered before its effect was sent.")
				, *Category.ToString());
		case EGameplayDebuggerInputAck::Superseded:
			return FString(TEXT("The server ran the input but dropped its answer, since too many inputs were waiting for an answer."));
		case EGameplayDebuggerInputAck::Unset:
			return FString(TEXT("The server sent no result for the input."));
		case EGameplayDebuggerInputAck::Ok:
			return FString();
		default:
			break;
		}
		return FString::Printf(TEXT("The server answered the input with an unknown result (%d)."), static_cast<int32>(Result));
	}

	FString JoinCategoryNames(const AGameplayDebuggerCategoryReplicator& Replicator)
	{
		return JoinNames(Replicator.GetNumCategories(), [&Replicator](const int32 Id) { return Replicator.GetCategory(Id)->GetCategoryName(); });
	}

	/** Why Name resolves to no category of Replicator, listing the known names; without a terminating period. */
	FString UnknownCategoryReason(const AGameplayDebuggerCategoryReplicator& Replicator, const FName Name)
	{
		return FString::Printf(TEXT("Unknown Gameplay Debugger category '%s'. Known: %s"), *Name.ToString(), *JoinCategoryNames(Replicator));
	}

	/** @return The id of the category named exactly Name, or unset after raising a script error that lists the known names. */
	TOptional<int32> FindCategoryOrRaise(const AGameplayDebuggerCategoryReplicator& Replicator, const FName Name)
	{
		const int32 CategoryId = Replicator.FindCategoryIdByName(Name);
		if (CategoryId != INDEX_NONE)
		{
			return CategoryId;
		}
		UKismetSystemLibrary::RaiseScriptError(UnknownCategoryReason(Replicator, Name) + TEXT("."));
		return {};
	}

	// the view a capture is drawn from when no player viewport gives one
	constexpr float DefaultCaptureFOV = 90.f;
	constexpr FIntPoint DefaultCaptureViewSize(1920, 1080);

	/** A view to capture DrawData text from. */
	struct FCaptureView
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		float FOV = DefaultCaptureFOV;
		FIntPoint Size = DefaultCaptureViewSize;
	};

	/**
	 * View the HUD is drawn from, in the order FGameplayDebuggerCategory::GetViewPoint uses.
	 * First comes the replicator's detached view, set by OnDebugDraw for ejected PIE and editor cameras.
	 * Next is the owning player's camera, and last the active level viewport.
	 * Size and FOV come from the owning player's viewport and camera when there is one.
	 */
	TOptional<FCaptureView> GetViewPoint(const AGameplayDebuggerCategoryReplicator& Replicator)
	{
		FCaptureView View;

		APlayerController* PC = Replicator.GetReplicationOwner();
		if (PC)
		{
			if (PC->PlayerCameraManager)
			{
				View.FOV = PC->PlayerCameraManager->GetFOVAngle();
			}
			const ULocalPlayer* LocalPlayer = PC->GetLocalPlayer();
			if (LocalPlayer && LocalPlayer->ViewportClient)
			{
				FVector2D ViewportSize;
				LocalPlayer->ViewportClient->GetViewportSize(ViewportSize);
				if (ViewportSize.X > 0. && ViewportSize.Y > 0.)
				{
					View.Size = FIntPoint(FMath::RoundToInt(ViewportSize.X), FMath::RoundToInt(ViewportSize.Y));
				}
			}
		}
#if WITH_EDITOR
		else if (GCurrentLevelEditingViewportClient)
		{
			// the editor-world HUD draws in the level viewport, which also supplies the detached view below once it has drawn
			View.FOV = GCurrentLevelEditingViewportClient->ViewFOV;
			const FViewport* EditorViewport = GCurrentLevelEditingViewportClient->Viewport;
			const FIntPoint ViewportSize = EditorViewport ? EditorViewport->GetSizeXY() : FIntPoint::ZeroValue;
			if (ViewportSize.X > 0 && ViewportSize.Y > 0)
			{
				View.Size = ViewportSize;
			}
		}
#endif // WITH_EDITOR

		FVector ViewDirection;
		if (Replicator.GetViewPoint(View.Location, ViewDirection))
		{
			View.Rotation = ViewDirection.Rotation();
			return View;
		}

		if (PC)
		{
			PC->GetPlayerViewPoint(View.Location, View.Rotation);
			return View;
		}

#if WITH_EDITOR
		if (GCurrentLevelEditingViewportClient)
		{
			View.Location = GCurrentLevelEditingViewportClient->GetViewLocation();
			View.Rotation = GCurrentLevelEditingViewportClient->GetViewRotation();
			return View;
		}
#endif // WITH_EDITOR
		return {};
	}

	/**
	 * The canvas DrawData text is captured on, shared by every category of one snapshot call.
	 * DrawData code projects labels and culls through Canvas->SceneView and reads canvas size and DPI, so both get real values.
	 */
	struct FCaptureCanvas : FNoncopyable
	{
		FCaptureCanvas(UWorld& World, const FCaptureView& CaptureView)
			: DummyCanvas(nullptr, nullptr, &World, World.Scene->GetShaderPlatform(), FCanvas::CDM_DeferDrawing, 1.0f)
			, ViewFamily(FSceneViewFamily::ConstructionValues(nullptr, World.Scene, FEngineShowFlags(ESFIM_Game)))
			, View(MakeViewInitOptions(ViewFamily, CaptureView))
		{
			CanvasObject = NewObject<UCanvas>(GetTransientPackage(), NAME_None, RF_Transient);
			CanvasObject->Init(CaptureView.Size.X, CaptureView.Size.Y, &View, &DummyCanvas);
		}

		~FCaptureCanvas()
		{
			CanvasObject->SceneView = nullptr;
			CanvasObject->Canvas = nullptr;
			CanvasObject->MarkAsGarbage();
		}

		static FSceneViewInitOptions MakeViewInitOptions(const FSceneViewFamily& Family, const FCaptureView& CaptureView)
		{
			FSceneViewInitOptions ViewInitOptions;
			ViewInitOptions.ViewFamily = &Family;
			ViewInitOptions.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, CaptureView.Size));
			ViewInitOptions.ViewOrigin = CaptureView.Location;
			ViewInitOptions.ViewRotationMatrix = FInverseRotationMatrix(CaptureView.Rotation)
				* FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
			ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(CaptureView.FOV * 0.5f)
				, static_cast<float>(CaptureView.Size.X), static_cast<float>(CaptureView.Size.Y), GNearClippingPlane);
			return ViewInitOptions;
		}

		FCanvas DummyCanvas;
		FSceneViewFamily ViewFamily;
		FSceneView View;
		UCanvas* CanvasObject = nullptr;
	};

	/** Appends Category's DrawData text to OutLines, drawn on CaptureCanvas. */
	void CaptureDrawData(FCaptureCanvas& CaptureCanvas, AGameplayDebuggerCategoryReplicator& Replicator, FGameplayDebuggerCategory& Category
		, TArray<FString>& OutLines)
	{
		APlayerController* OwnerPC = Replicator.GetReplicationOwner();
		FGameplayDebuggerCanvasContext CanvasContext(CaptureCanvas.CanvasObject, GEngine->GetSmallFont(), &OutLines);
		CanvasContext.World = Replicator.GetWorld();
		CanvasContext.PlayerController = OwnerPC;

		Category.DrawData(OwnerPC, CanvasContext);
	}
} // UE::GameplayDebugger::Private
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

namespace UE::GameplayDebugger::Private
{
	constexpr const TCHAR* const CompiledOutReason = TEXT("Gameplay Debugger is compiled out of this build.");

	// an async function reports even this through its result, so a script awaiting it gets the reason instead of a null
	template<typename ResultType = UAsyncFunctionResultVoid>
	ResultType* MakeCompiledOutResult()
	{
		return UE::AsyncFunctionResult::MakeErrorResult<ResultType>(CompiledOutReason);
	}

	void RaiseCompiledOut()
	{
		UKismetSystemLibrary::RaiseScriptError(CompiledOutReason);
	}
}

#if WITH_GAMEPLAY_DEBUGGER_MENU
namespace UE::GameplayDebugger::Private
{
	UAsyncFunctionResultVoid* MakeCompletedResult()
	{
		UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
		Result->SetCompleted();
		return Result;
	}

	template<typename ResultType = UAsyncFunctionResultVoid>
	ResultType* MakeErrorResult(const FString& Reason)
	{
		return UE::AsyncFunctionResult::MakeErrorResult<ResultType>(Reason + TEXT("."));
	}

	const TCHAR* InactiveReason()
	{
		return TEXT("The Gameplay Debugger is not active; activate it with SetGameplayDebuggerActive (set_gameplay_debugger_active in Python) first");
	}

}

bool UGameplayDebuggerSubsystem::FPendingRequest::IsFor(const EKind InKind, const AGameplayDebuggerCategoryReplicator& InReplicator) const
{
	return Kind == InKind && Replicator.Get() == &InReplicator;
}

UGameplayDebuggerSubsystem::FPendingRequest& UGameplayDebuggerSubsystem::AddPendingRequest(const FPendingRequest::EKind Kind
	, AGameplayDebuggerCategoryReplicator& Replicator, UAsyncFunctionResult& Result)
{
	FPendingRequest& Request = PendingRequests.AddDefaulted_GetRef();
	Request.Kind = Kind;
	Request.Replicator = &Replicator;
	Request.Result = TStrongObjectPtr<UAsyncFunctionResult>(&Result);
	if (!PollHandle.IsValid())
	{
		PollHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGameplayDebuggerSubsystem::PollPendingRequests));
	}
	return Request;
}

bool UGameplayDebuggerSubsystem::PollPendingRequests(float)
{
	using namespace UE::GameplayDebugger::Private;

	// a request leaves the list before its result is signaled
	// a listener may call back into this subsystem
	struct FSettled
	{
		TStrongObjectPtr<UAsyncFunctionResult> Result;
		FString Error;
		FName RememberedCategory;
		bool bRememberedEnabled = false;
		TWeakObjectPtr<AActor> Actor;
	};
	TArray<FSettled> Settled;

	for (int32 Index = PendingRequests.Num() - 1; Index >= 0; --Index)
	{
		FPendingRequest& Request = PendingRequests[Index];
		AGameplayDebuggerCategoryReplicator* Replicator = Request.Replicator.Get();
		TOptional<FString> Outcome;
		if (Request.Result->IsCanceled())
		{
			Outcome = UE::AsyncFunctionResult::CancelError;
		}
		else if (!Replicator)
		{
			Outcome = FString(TEXT("The Gameplay Debugger went away before the server confirmed."));
		}
		else
		{
			switch (Request.Kind)
			{
			case FPendingRequest::EKind::Activation:
				if (Replicator->IsEnabled() == Request.bTargetEnabled)
				{
					Outcome = FString();
				}
				break;

			case FPendingRequest::EKind::Category:
			{
				const int32 CategoryId = Replicator->FindCategoryIdByName(Request.Category);
				if (!Replicator->IsEnabled())
				{
					// the server replicates category flags only while the tool is on, so this request can no longer be confirmed
					Outcome = FString(TEXT("The Gameplay Debugger was deactivated before the server confirmed the category change."));
				}
				else if (CategoryId == INDEX_NONE)
				{
					Outcome = FString::Printf(TEXT("Category '%s' is no longer registered."), *Request.Category.ToString());
				}
				else if (Replicator->IsCategoryEnabled(CategoryId) == Request.bTargetEnabled)
				{
					Outcome = FString();
				}
				break;
			}

			case FPendingRequest::EKind::DebugActor:
			{
				const bool bEchoed = Request.bActorIsNull ? !Replicator->HasDebugActor() : Replicator->GetDebugActor() == Request.Actor.Get();
				// the server bumps the counter once per applied change
				// more bumps than this request means a later selection won
				const int16 NumCounterChanges = static_cast<int16>(Replicator->GetDebugActorCounter() - Request.BaseCounter);
				// a destroyed request actor reads as null, which a cleared selection would echo
				// the destruction is checked first
				if (!Request.bActorIsNull && !Request.Actor.IsValid())
				{
					Outcome = FString(TEXT("The requested actor was destroyed before the server confirmed."));
				}
				else if (bEchoed)
				{
					Outcome = FString();
				}
				else if (NumCounterChanges > 1)
				{
					Outcome = FString(TEXT("The selection was superseded by another selection."));
				}
				break;
			}

			case FPendingRequest::EKind::CategoryInput:
			{
				if (!Request.bAcked)
				{
					const uint16 Serial = Request.InputSerial;
					const FGameplayDebuggerCategoryInputAck* Ack = Replicator->GetCategoryInputAcks().FindByPredicate(
						[Serial](const FGameplayDebuggerCategoryInputAck& Candidate) { return Candidate.Serial == Serial; });
					if (Ack)
					{
						if (Ack->Result == EGameplayDebuggerInputAck::Ok)
						{
							Request.bAcked = true;
							Request.AckedPackVersions = Ack->PackDataVersions;
						}
						else
						{
							Outcome = DescribeInputAckFailure(Ack->Result, Request.Category, Request.Handler);
						}
						Replicator->ConsumeCategoryInputAck(Serial);
					}
				}
				if (Outcome.IsSet())
				{
					break;
				}

				// the server collects a category only while the tool and the category are on, so the acked versions could never arrive
				const int32 CategoryId = Replicator->FindCategoryIdByName(Request.Category);
				if (!Replicator->IsEnabled())
				{
					Outcome = FString(TEXT("The Gameplay Debugger was deactivated before the server answered the input."));
				}
				else if (CategoryId == INDEX_NONE)
				{
					Outcome = FString::Printf(TEXT("Category '%s' is no longer registered."), *Request.Category.ToString());
				}
				else if (!Replicator->IsCategoryEnabled(CategoryId))
				{
					Outcome = FString::Printf(TEXT("Category '%s' was disabled before the server answered the input."), *Request.Category.ToString());
				}
				else if (Request.bAcked)
				{
					// every pack has reached the acked version (int16 wrap-aware) and finished its packets
					const FGameplayDebuggerCategory& Category = Replicator->GetCategory(CategoryId).Get();
					bool bArrived = true;
					for (int32 PackId = 0; PackId < Request.AckedPackVersions.Num() && PackId < Category.GetNumDataPacks(); ++PackId)
					{
						const int16 Behind
							= static_cast<int16>(Category.GetDataPackHeaderCopy(PackId).DataVersion - Request.AckedPackVersions[PackId]);
						if (Behind < 0 || Category.IsDataPackReplicating(PackId))
						{
							bArrived = false;
							break;
						}
					}
					if (bArrived)
					{
						Outcome = FString();
					}
				}
				break;
			}
			}
		}

		if (Outcome.IsSet())
		{
			FSettled& Done = Settled.AddDefaulted_GetRef();
			Done.Result = Request.Result;
			Done.Error = MoveTemp(Outcome.GetValue());
			Done.Actor = Request.Actor;
			if (Request.Kind == FPendingRequest::EKind::Category && Request.bRemember && Done.Error.IsEmpty())
			{
				Done.RememberedCategory = Request.Category;
				Done.bRememberedEnabled = Request.bTargetEnabled;
			}
			PendingRequests.RemoveAt(Index);
		}
	}

	const bool bKeepPolling = !PendingRequests.IsEmpty();
	if (!bKeepPolling)
	{
		PollHandle.Reset();
	}

	for (FSettled& Done : Settled)
	{
		// unlike the slot key, which saves on request, the remembered set changes only once the server confirms
		if (!Done.RememberedCategory.IsNone())
		{
			UGameplayDebuggerRuntimeSettings::SetCategoryRemembered(Done.RememberedCategory, Done.bRememberedEnabled);
		}
		if (Done.Error.IsEmpty())
		{
			CompleteResult(*Done.Result, Done.Actor.Get());
		}
		else
		{
			Done.Result->SetError(Done.Error);
		}
	}
	return bKeepPolling;
}

void UGameplayDebuggerSubsystem::FailPendingRequests(const FString& Reason)
{
	TArray<FPendingRequest> Failing = MoveTemp(PendingRequests);
	if (PollHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PollHandle);
		PollHandle.Reset();
	}
	for (FPendingRequest& Request : Failing)
	{
		Request.Result->SetError(Reason);
	}
}

bool UGameplayDebuggerSubsystem::HasPendingRequest(const AGameplayDebuggerCategoryReplicator& Replicator, const FPendingRequest::EKind Kind
	, const FName Category) const
{
	return PendingRequests.ContainsByPredicate([&Replicator, Kind, Category](const FPendingRequest& Request)
	{
		return Request.IsFor(Kind, Replicator) && (Kind != FPendingRequest::EKind::Category || Request.Category == Category);
	});
}

bool UGameplayDebuggerSubsystem::HasPendingActorRequest(const AGameplayDebuggerCategoryReplicator& Replicator) const
{
	return HasPendingRequest(Replicator, FPendingRequest::EKind::DebugActor);
}
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

void UGameplayDebuggerSubsystem::Deinitialize()
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	FailPendingRequests(TEXT("The world was torn down before the server confirmed."));
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	Super::Deinitialize();
}

bool UGameplayDebuggerSubsystem::IsAvailable(APlayerController* Player) const
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	return FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason) != nullptr;
#else
	return false;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SetGameplayDebuggerActive(const bool bActive, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	if (HasPendingRequest(Replicator, FPendingRequest::EKind::Activation))
	{
		return MakeErrorResult(TEXT("The previous Gameplay Debugger toggle has not been confirmed by the server yet"));
	}
	const FString Refusal = FGameplayDebuggerScriptAccess::GetActivationRefusal(*Controller, bActive);
	if (!Refusal.IsEmpty())
	{
		return MakeErrorResult(Refusal);
	}

	AActor* SelectedActor = FGameplayDebuggerScriptAccess::SetActive(*Controller, bActive);
	if (Replicator.HasAuthority() || Replicator.IsEnabled() == bActive)
	{
		return MakeCompletedResult();
	}

	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	AddPendingRequest(FPendingRequest::EKind::Activation, Replicator, *Result).bTargetEnabled = bActive;

	// the activation's own actor selection is tracked so snapshots report pending until it echoes
	// a client-only actor never echoes
	if (SelectedActor && Replicator.GetDebugActor() != SelectedActor && !IsClientOnlyActor(Replicator, SelectedActor))
	{
		FPendingRequest& ActorRequest = AddPendingRequest(FPendingRequest::EKind::DebugActor, Replicator, *NewObject<UAsyncFunctionResultVoid>());
		ActorRequest.Actor = SelectedActor;
		ActorRequest.BaseCounter = Replicator.GetDebugActorCounter();
	}
	return Result;
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

bool UGameplayDebuggerSubsystem::IsGameplayDebuggerActive(APlayerController* Player) const
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player);
	return Controller && FGameplayDebuggerScriptAccess::IsActive(*Controller);
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
	return false;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SetDebugActor(AActor* DebugActor, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	if (DebugActor && DebugActor->GetWorld() != Replicator.GetWorld())
	{
		return MakeErrorResult(FString::Printf(TEXT("Actor '%s' is in world '%s', the debugger in '%s'")
			, *DebugActor->GetName(), *GetPathNameSafe(DebugActor->GetWorld()), *GetPathNameSafe(Replicator.GetWorld())));
	}

	if (DebugActor && IsClientOnlyActor(Replicator, DebugActor))
	{
		return MakeErrorResult(FString::Printf(
			TEXT("Actor '%s' exists only on this client; the server cannot select it. Pick a replicated or level-placed actor")
			, *DebugActor->GetName()));
	}

	// a newer selection wins
	// the request still waiting for its echo leaves the list now and is told once this selection is in place,
	// since a listener on it may select again and must land after this call, not under it
	TArray<TStrongObjectPtr<UAsyncFunctionResult>> Superseded;
	const auto IsSuperseded = [&Replicator](const FPendingRequest& Request) { return Request.IsFor(FPendingRequest::EKind::DebugActor, Replicator); };
	for (const FPendingRequest& Request : PendingRequests)
	{
		if (IsSuperseded(Request))
		{
			Superseded.Add(Request.Result);
		}
	}
	PendingRequests.RemoveAll(IsSuperseded);
	const auto SignalSuperseded = [&Superseded]()
	{
		for (const TStrongObjectPtr<UAsyncFunctionResult>& Result : Superseded)
		{
			Result->SetError(TEXT("The selection was superseded by another selection."));
		}
	};

	const int16 BaseCounter = Replicator.GetDebugActorCounter();
	{
		const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
		Replicator.SetDebugActor(DebugActor);
	}
	FGameplayDebuggerScriptAccess::CollectIfAuthority(Replicator);

	const bool bAlreadyEchoed = DebugActor ? Replicator.GetDebugActor() == DebugActor : !Replicator.HasDebugActor();
	if (Replicator.HasAuthority() || bAlreadyEchoed)
	{
		SignalSuperseded();
		return MakeCompletedResult();
	}

	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	FPendingRequest& Request = AddPendingRequest(FPendingRequest::EKind::DebugActor, Replicator, *Result);
	Request.Actor = DebugActor;
	Request.bActorIsNull = DebugActor == nullptr;
	Request.BaseCounter = BaseCounter;
	SignalSuperseded();
	return Result;
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SetDebugActorByName(const FName ActorName, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	if (ActorName.IsNone())
	{
		return MakeErrorResult(TEXT("No actor name given; SetDebugActor with no actor clears the selection"));
	}

	UWorld* World = FGameplayDebuggerScriptAccess::GetReplicator(*Controller).GetWorld();
	TArray<AActor*> Found;
	for (AActor* Actor : TActorRange<AActor>(World))
	{
		if (Actor->GetFName() == ActorName)
		{
			Found.Add(Actor);
		}
	}
	if (Found.IsEmpty())
	{
		return MakeErrorResult(FString::Printf(TEXT("No actor named '%s' in world '%s'"), *ActorName.ToString(), *World->GetPathName()));
	}
	if (Found.Num() > 1)
	{
		// one name per level, so this is the same name in several levels of the world
		TArray<FString> Paths;
		for (const AActor* Actor : Found)
		{
			Paths.Add(Actor->GetPathName());
		}
		return MakeErrorResult(FString::Printf(TEXT("%d actors are named '%s': %s. Select one of them with SetDebugActor"), Found.Num()
			, *ActorName.ToString(), *FString::Join(Paths, TEXT(", "))));
	}
	return SetDebugActor(Found[0], Player);
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultObject* UGameplayDebuggerSubsystem::PickDebugActor(APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult<UAsyncFunctionResultObject>(Reason);
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	if (!Replicator.GetReplicationOwner())
	{
		return MakeErrorResult<UAsyncFunctionResultObject>(TEXT("Picking needs a player; the editor world's Gameplay Debugger has none"));
	}
	if (HasPendingActorRequest(Replicator))
	{
		return MakeErrorResult<UAsyncFunctionResultObject>(TEXT("The previous selection has not been confirmed by the server yet"));
	}

	AActor* Picked = FGameplayDebuggerScriptAccess::FindActorInView(*Controller);
	if (!Picked)
	{
		return MakeErrorResult<UAsyncFunctionResultObject>(TEXT("No pawn in view to pick; the selection is unchanged"));
	}
	// same refusal as SetDebugActor, before anything is sent
	// such an actor resolves to null on the server
	if (IsClientOnlyActor(Replicator, Picked))
	{
		return MakeErrorResult<UAsyncFunctionResultObject>(FString::Printf(
			TEXT("The pawn in view, '%s', exists only on this client; the server cannot select it. The selection is unchanged"), *Picked->GetName()));
	}

	const int16 BaseCounter = Replicator.GetDebugActorCounter();
	FGameplayDebuggerScriptAccess::SelectPicked(*Controller, Picked);
	FGameplayDebuggerScriptAccess::CollectIfAuthority(Replicator);

	UAsyncFunctionResultObject* Result = NewObject<UAsyncFunctionResultObject>();
	if (Replicator.HasAuthority() || Replicator.GetDebugActor() == Picked)
	{
		Result->SetValue(Picked);
		return Result;
	}

	FPendingRequest& Request = AddPendingRequest(FPendingRequest::EKind::DebugActor, Replicator, *Result);
	Request.Actor = Picked;
	Request.BaseCounter = BaseCounter;
	return Result;
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult<UAsyncFunctionResultObject>();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

AActor* UGameplayDebuggerSubsystem::GetDebugActor(APlayerController* Player) const
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player);
	return Controller ? FGameplayDebuggerScriptAccess::GetReplicator(*Controller).GetDebugActor() : nullptr;
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
	return nullptr;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

FGameplayDebuggerState UGameplayDebuggerSubsystem::GetState(APlayerController* Player) const
{
	FGameplayDebuggerState State;
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player);
	if (!Controller)
	{
		return State;
	}
	const AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	State.bIsEnabled = Replicator.IsEnabled();
	State.bIsLocallyEnabled = Controller->IsLocallyEnabled();
	State.bIsEditorWorld = !GetWorld()->IsGameWorld();
	State.DebugActor = Replicator.GetDebugActor();
	State.DebugActorName = Replicator.GetDebugActorName();
	State.DebugActorRole = State.DebugActor ? State.DebugActor->GetLocalRole() : ROLE_None;
	State.DebugActorSyncCounter = Replicator.GetDebugActorCounter();
	State.ActiveRowIndex = FGameplayDebuggerScriptAccess::GetActiveRow(*Controller);
	State.NumRows = FGameplayDebuggerScriptAccess::GetNumRows(*Controller);
	State.bHasDetachedViewPoint = Replicator.GetViewPoint(State.ViewLocation, State.ViewDirection);
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	return State;
}

TArray<FGameplayDebuggerCategoryState> UGameplayDebuggerSubsystem::GetCategories(APlayerController* Player) const
{
	TArray<FGameplayDebuggerCategoryState> Result;
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	if (const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player))
	{
		const AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
		for (int32 CategoryId = 0; CategoryId < Replicator.GetNumCategories(); ++CategoryId)
		{
			FGameplayDebuggerCategory& Category = Replicator.GetCategory(CategoryId).Get();
			FGameplayDebuggerCategoryState& State = Result.AddDefaulted_GetRef();
			State.Name = Category.GetCategoryName();
			State.bEnabled = Replicator.IsCategoryEnabled(CategoryId);
			State.CategoryId = CategoryId;
			State.SlotIndex = FGameplayDebuggerScriptAccess::FindSlot(*Controller, CategoryId);
			State.SlotName = FGameplayDebuggerScriptAccess::GetSlotName(*Controller, State.SlotIndex);
			State.RowIndex = State.SlotIndex == INDEX_NONE ? INDEX_NONE : State.SlotIndex / FGameplayDebuggerScriptAccess::GetNumCategoriesPerRow();
			State.bIsLocal = Category.IsCategoryLocal();
			State.bHasAuthority = Category.IsCategoryAuth();
			State.bShowOnlyWithDebugActor = Category.IsShowingOnlyWithDebugActor();
			State.InputHandlers = DescribeInputHandlers(Category);
		}
	}
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	return Result;
}

TArray<FGameplayDebuggerExtensionDescription> UGameplayDebuggerSubsystem::GetExtensions(APlayerController* Player) const
{
	TArray<FGameplayDebuggerExtensionDescription> Result;
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	if (const UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player))
	{
		const AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
		for (int32 ExtensionId = 0; ExtensionId < Replicator.GetNumExtensions(); ++ExtensionId)
		{
			FGameplayDebuggerExtension& Extension = Replicator.GetExtension(ExtensionId).Get();
			FGameplayDebuggerExtensionDescription& Description = Result.AddDefaulted_GetRef();
			Description.Name = Extension.GetExtensionName();
			Description.bActive = Extension.IsExtensionActive();
			Description.Description = Extension.GetDescription();
			Extension.DescribeState(Description.State);
			Description.InputHandlers = DescribeInputHandlers(Extension);
		}
	}
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	return Result;
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SetCategoryEnabled(const FName Category, const bool bEnabled, const bool bRemember
	, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	const int32 CategoryId = Replicator.FindCategoryIdByName(Category);
	if (CategoryId == INDEX_NONE)
	{
		return MakeErrorResult(UnknownCategoryReason(Replicator, Category));
	}
	// the server replicates category flags only while the tool is on, so a client's change could never be confirmed
	if (!Replicator.HasAuthority() && !Replicator.IsEnabled())
	{
		return MakeErrorResult(TEXT("Activate the Gameplay Debugger first; a client receives category state only while it is active"));
	}
	if (HasPendingRequest(Replicator, FPendingRequest::EKind::Category, Category))
	{
		return MakeErrorResult(FString::Printf(TEXT("The previous change to category '%s' has not been confirmed by the server yet")
			, *Category.ToString()));
	}

	{
		const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
		Replicator.SetCategoryEnabled(CategoryId, bEnabled);
	}
	FGameplayDebuggerScriptAccess::CollectIfAuthority(Replicator);

	if (Replicator.HasAuthority() || Replicator.IsCategoryEnabled(CategoryId) == bEnabled)
	{
		if (bRemember)
		{
			UGameplayDebuggerRuntimeSettings::SetCategoryRemembered(Category, bEnabled);
		}
		return MakeCompletedResult();
	}

	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	FPendingRequest& Request = AddPendingRequest(FPendingRequest::EKind::Category, Replicator, *Result);
	Request.Category = Category;
	Request.bTargetEnabled = bEnabled;
	Request.bRemember = bRemember;
	return Result;
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

void UGameplayDebuggerSubsystem::SetActiveRow(const int32 RowIndex, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player);
	if (!Controller)
	{
		return;
	}
	const int32 NumRows = FGameplayDebuggerScriptAccess::GetNumRows(*Controller);
	if (RowIndex < 0 || RowIndex >= NumRows)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Row %d is out of range; the Gameplay Debugger HUD has %d category rows (0 to %d)."), RowIndex, NumRows, NumRows - 1));
		return;
	}
	FGameplayDebuggerScriptAccess::SetActiveRow(*Controller, RowIndex);
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SendCategoryInput(const FName Category, const FName HandlerName, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	if (!FGameplayDebuggerScriptAccess::IsActive(*Controller))
	{
		return MakeErrorResult(InactiveReason());
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	const int32 CategoryId = Replicator.FindCategoryIdByName(Category);
	if (CategoryId == INDEX_NONE)
	{
		return MakeErrorResult(UnknownCategoryReason(Replicator, Category));
	}
	FGameplayDebuggerCategory& CategoryOb = Replicator.GetCategory(CategoryId).Get();
	const int32 HandlerId = CategoryOb.FindInputHandlerIdByName(HandlerName);
	if (HandlerId == INDEX_NONE)
	{
		return MakeErrorResult(FString::Printf(TEXT("Gameplay Debugger category '%s' has no input handler '%s'. Known: %s"), *Category.ToString()
			, *HandlerName.ToString(), *JoinHandlerNames(CategoryOb)));
	}
	// the HUD drops a key for a disabled category silently
	if (!Replicator.IsCategoryEnabled(CategoryId))
	{
		return MakeErrorResult(FString::Printf(TEXT("Gameplay Debugger category '%s' is disabled; enable it with SetCategoryEnabled first")
			, *Category.ToString()));
	}

	if (CategoryOb.GetInputHandler(HandlerId).Mode == EGameplayDebuggerInputMode::Local || Replicator.HasAuthority())
	{
		{
			const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
			Replicator.SendCategoryInputEvent(CategoryId, HandlerId);
		}
		FGameplayDebuggerScriptAccess::CollectIfAuthority(Replicator);
		return MakeCompletedResult();
	}

	if (HasPendingRequest(Replicator, FPendingRequest::EKind::CategoryInput))
	{
		return MakeErrorResult(TEXT("The previous Gameplay Debugger input has not been answered by the server yet"));
	}
	const uint16 Serial = NextInputSerial++;
	// an issued serial must not match the unset one of an ack or request not yet filled in
	if (NextInputSerial == UE::GameplayDebugger::UnsetInputSerial)
	{
		++NextInputSerial;
	}
	// a held ack with this serial is left from a request that settled without reading it before the counter wrapped
	Replicator.ConsumeCategoryInputAck(Serial);
	{
		const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
		Replicator.SendCategoryInputEventByName(Category, HandlerName, Serial);
	}

	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	FPendingRequest& Request = AddPendingRequest(FPendingRequest::EKind::CategoryInput, Replicator, *Result);
	Request.Category = Category;
	Request.Handler = HandlerName;
	Request.InputSerial = Serial;
	return Result;
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

UAsyncFunctionResultVoid* UGameplayDebuggerSubsystem::SendExtensionInput(const FName ExtensionName, const FName HandlerName
	, APlayerController* Player)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	FString Reason;
	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::ResolveController(GetWorld(), Player, Reason);
	if (!Controller)
	{
		return MakeErrorResult(Reason);
	}
	if (!FGameplayDebuggerScriptAccess::IsActive(*Controller))
	{
		return MakeErrorResult(InactiveReason());
	}
	// SetEnabled leaves extensions off in Simulate, and their handlers act on the owning player
	if (FGameplayDebuggerAddonBase::IsSimulateInEditor())
	{
		return MakeErrorResult(TEXT("Gameplay Debugger extensions are disabled in Simulate"));
	}
	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	if (Replicator.IsEditorWorldReplicator())
	{
		return MakeErrorResult(TEXT("The editor world's Gameplay Debugger has no player for extensions to act on"));
	}
	const int32 ExtensionId = FindExtensionId(Replicator, ExtensionName);
	if (ExtensionId == INDEX_NONE)
	{
		return MakeErrorResult(FString::Printf(TEXT("Unknown Gameplay Debugger extension '%s'. Known: %s"), *ExtensionName.ToString()
			, *JoinExtensionNames(Replicator)));
	}
	FGameplayDebuggerExtension& Extension = Replicator.GetExtension(ExtensionId).Get();
	const int32 HandlerId = Extension.FindInputHandlerIdByName(HandlerName);
	if (HandlerId == INDEX_NONE)
	{
		return MakeErrorResult(FString::Printf(TEXT("Gameplay Debugger extension '%s' has no input handler '%s'. Known: %s")
			, *ExtensionName.ToString(), *HandlerName.ToString(), *JoinHandlerNames(Extension)));
	}

	{
		const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
		Replicator.SendExtensionInputEvent(ExtensionId, HandlerId);
	}
	// a Replicated extension handler travels through the index RPC without an answer, so the result is complete once sent
	return MakeCompletedResult();
#else
	return UE::GameplayDebugger::Private::MakeCompiledOutResult();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}

TArray<FGameplayDebuggerCategorySnapshot> UGameplayDebuggerSubsystem::GetCategorySnapshots(const TArray<FName>& Categories
	, const bool bStripMarkup, APlayerController* Player)
{
	TArray<FGameplayDebuggerCategorySnapshot> Result;
#if WITH_GAMEPLAY_DEBUGGER_MENU
	using namespace UE::GameplayDebugger::Private;

	UGameplayDebuggerLocalController* Controller = FGameplayDebuggerScriptAccess::FindController(GetWorld(), Player);
	if (!Controller)
	{
		return Result;
	}
	if (!FGameplayDebuggerScriptAccess::IsActive(*Controller))
	{
		UKismetSystemLibrary::RaiseScriptError(FString(InactiveReason()) + TEXT("."));
		return Result;
	}

	AGameplayDebuggerCategoryReplicator& Replicator = FGameplayDebuggerScriptAccess::GetReplicator(*Controller);
	TArray<int32> Selected;
	if (Categories.IsEmpty())
	{
		for (int32 CategoryId = 0; CategoryId < Replicator.GetNumCategories(); ++CategoryId)
		{
			if (Replicator.IsCategoryEnabled(CategoryId))
			{
				Selected.Add(CategoryId);
			}
		}
	}
	for (const FName Name : Categories)
	{
		const TOptional<int32> CategoryId = FindCategoryOrRaise(Replicator, Name);
		if (!CategoryId)
		{
			return {};
		}
		if (!Replicator.IsCategoryEnabled(*CategoryId))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Gameplay Debugger category '%s' is disabled. Enable it with SetCategoryEnabled (set_category_enabled in Python); ")
				TEXT("on a client the change shows here once the server has applied it.")
				, *Name.ToString()));
			return {};
		}
		Selected.AddUnique(*CategoryId);
	}

	// a client's activation shows previous-session data until the server's enable comes back
	const bool bSnapshotsStale = HasPendingActorRequest(Replicator)
		|| !Replicator.IsEnabled();

	APlayerController* OwnerPC = Replicator.GetReplicationOwner();
	const bool bHasDebugActor = Replicator.HasDebugActor();
	// built for the first drawn category and shared by the rest
	TOptional<FCaptureCanvas> CaptureCanvas;
	for (const int32 CategoryId : Selected)
	{
		FGameplayDebuggerCategory& Category = Replicator.GetCategory(CategoryId).Get();
		FGameplayDebuggerCategorySnapshot& Snapshot = Result.AddDefaulted_GetRef();
		Snapshot.Category = Category.GetCategoryName();
		Snapshot.bDataPending = bSnapshotsStale;
		Snapshot.bDrawnOnHud = Category.ShouldDrawCategory(bHasDebugActor);

		// client-collecting categories collect right before drawing, as UGameplayDebuggerLocalController::OnDebugDraw does,
		// and before DescribeState so State and Lines come from the same collect
		if (Snapshot.bDrawnOnHud && !Category.IsCategoryAuth() && Category.ShouldCollectDataOnClient())
		{
			// a client collect may send the replicator's Server* RPCs, as a category selecting a debug actor does
			const FGameplayDebuggerScriptAccess::FRouteRPCsToServer RPCScope = FGameplayDebuggerScriptAccess::RouteRPCsToServer();
			Category.CollectData(OwnerPC, Replicator.GetDebugActor());
		}
		Category.DescribeState(Snapshot.State);
		for (int32 DataPackId = 0; DataPackId < Category.GetNumDataPacks(); ++DataPackId)
		{
			const FGameplayDebuggerDataPack::FHeader Header = Category.GetDataPackHeaderCopy(DataPackId);
			FGameplayDebuggerDataPackInfo& Pack = Snapshot.DataPacks.AddDefaulted_GetRef();
			Pack.Index = DataPackId;
			Pack.DataVersion = Header.DataVersion;
			Pack.SyncCounter = Header.SyncCounter;
			Pack.DataSize = Header.DataSize;
			Pack.bIsReplicating = Category.IsDataPackReplicating(DataPackId);
			Pack.Progress = Category.GetDataPackProgress(DataPackId);
			// version 0 on a client means nothing has arrived from the server, whose first replication always bumps it
			if (Pack.bIsReplicating || Header.SyncCounter != Replicator.GetDebugActorCounter()
				|| (!Replicator.HasAuthority() && Header.DataVersion == FGameplayDebuggerDataPackHeader::InitialDataVersion))
			{
				Snapshot.bDataPending = true;
			}
		}

		// the HUD hides categories that need a debug actor when there is none
		if (!Snapshot.bDrawnOnHud)
		{
			continue;
		}

		for (const FString& ReplicatedLine : Category.GetReplicatedLinesCopy())
		{
			TArray<FString> SplitLines;
			ReplicatedLine.ParseIntoArrayLines(SplitLines, /*bCullEmpty*/false);
			// the HUD prints each replicated line from white and carries a color tag across its newlines
			FColor LineStartColor = FColor::White;
			for (FString& SplitLine : SplitLines)
			{
				const FColor LineEndColor = GetColorAfter(SplitLine, LineStartColor);
				if (LineStartColor != FColor::White)
				{
					SplitLine = MakeColorTag(LineStartColor) + SplitLine;
				}
				LineStartColor = LineEndColor;
			}
			Snapshot.Lines.Append(MoveTemp(SplitLines));
		}
		if (!CaptureCanvas.IsSet())
		{
			// DrawData code may dereference Canvas->SceneView, so nothing is captured without a view
			UWorld* World = Replicator.GetWorld();
			const TOptional<FCaptureView> View = World->Scene ? GetViewPoint(Replicator) : TOptional<FCaptureView>();
			if (!View.IsSet())
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("World '%s' has no view to capture the Gameplay Debugger from: no player camera, detached view or level viewport.")
					, *GetPathNameSafe(World)));
				return {};
			}
			CaptureCanvas.Emplace(*World, View.GetValue());
		}
		CaptureDrawData(CaptureCanvas.GetValue(), Replicator, Category, Snapshot.Lines);
		Snapshot.Shapes = Category.GetReplicatedShapesCopy();

		if (bStripMarkup)
		{
			for (FString& Line : Snapshot.Lines)
			{
				Line = StripColorMarkup(Line);
			}
		}
	}
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	return Result;
}

TArray<FName> UGameplayDebuggerSubsystem::GetRememberedCategories()
{
	TArray<FName> Names;
#if WITH_GAMEPLAY_DEBUGGER_MENU
	Names = GetDefault<UGameplayDebuggerRuntimeSettings>()->EnabledCategories.Array();
	Names.Sort(FNameLexicalLess());
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
	return Names;
}

void UGameplayDebuggerSubsystem::SetRememberedCategories(const TArray<FName>& CategoryNames)
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
	Settings->EnabledCategories = TSet<FName>(CategoryNames);
	Settings->SaveConfig();
#else
	UE::GameplayDebugger::Private::RaiseCompiledOut();
#endif // WITH_GAMEPLAY_DEBUGGER_MENU
}
