// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionRewindDebuggerExtension.h"

#include "CanvasItem.h"
#include "Common/ProviderLock.h"
#include "Debug/DebugDrawService.h"
#include "Editor.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Modules/ModuleManager.h"
#include "PerceptionDebugDrawSubsystem.h"
#include "PerceptionDrawing.h"
#include "PerceptionRewindOverlay.h"
#include "PerceptionTraceNames.h"
#include "PerceptionTraceProvider.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "ShowFlags/EditorShowFlags.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::VersePerception::Editor
{

namespace PerceptionRewindDebuggerExtensionLocals
{
	/** Whether the Rewind Debugger overlay draws recorded perception in the viewport. */
	bool GRewindDraw = true;
	FAutoConsoleVariableRef CVarRewindDraw(
		TEXT("ai.debug.VersePerception.RewindDraw"),
		GRewindDraw,
		TEXT("Draws recorded Verse perception (cones, volumes, detection lines) in the viewport at the Rewind Debugger's scrub time."),
		ECVF_Default);

	/** Whether the overlay also draws its text labels in the viewport. */
	bool GRewindDrawLabels = true;
	FAutoConsoleVariableRef CVarRewindDrawLabels(
		TEXT("ai.debug.VersePerception.RewindDrawLabels"),
		GRewindDrawLabels,
		TEXT("Draws the Rewind Debugger perception overlay's text labels (detector names, detection states) in the viewport."),
		ECVF_Default);

	/** Whether the overlay draws the reach rings of engine noises. */
	bool GRewindDrawNoises = true;
	FAutoConsoleVariableRef CVarRewindDrawNoises(
		TEXT("ai.debug.VersePerception.RewindDrawNoises"),
		GRewindDrawNoises,
		TEXT("Draws a fading ring of radius Reach around each engine noise UHearingNoiseBridge delivered, at the Rewind Debugger's scrub time."),
		ECVF_Default);

	/** Pixels between a label and its projected anchor. */
	constexpr float LabelOffsetPixels = 12.f;

	/** Whether the gameplay provider places ObjectId's recorded lifetime around Time; true when it has no lifetime for it. */
	bool IsAliveAt(const IGameplayProvider* GameplayProvider, uint64 ObjectId, double Time)
	{
		if (GameplayProvider == nullptr)
		{
			return true;
		}
		const TRange<double> Lifetime = GameplayProvider->GetObjectRecordingLifetime(RewindDebugger::FObjectId(ObjectId));
		return Lifetime.IsEmpty() || Lifetime.Contains(Time);
	}

	/** Whether the Rewind Debugger's tab is open in the level editor. */
	bool IsRewindDebuggerTabOpen()
	{
		const FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const IRewindDebuggerModule* RewindDebuggerModule = FModuleManager::GetModulePtr<IRewindDebuggerModule>("RewindDebugger");
		const TSharedPtr<FTabManager> TabManager = LevelEditorModule != nullptr ? LevelEditorModule->GetLevelEditorTabManager() : nullptr;
		return TabManager.IsValid() && RewindDebuggerModule != nullptr && TabManager->FindExistingLiveTab(FTabId(RewindDebuggerModule->GetMainTabName())).IsValid();
	}

	/** Invalidates the level viewports showing World. */
	void InvalidateViewports(const UWorld& World)
	{
		if (GEditor == nullptr)
		{
			return;
		}
		for (FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
		{
			if (ViewportClient != nullptr && ViewportClient->GetWorld() == &World)
			{
				ViewportClient->Invalidate(false, false);
			}
		}
	}
}

FPerceptionRewindDebuggerExtension::FPerceptionRewindDebuggerExtension()
{
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FPerceptionRewindDebuggerExtension::OnWorldCleanup);
	EditorDebugDrawHandle = UDebugDrawService::Register(TEXT("Editor"), FDebugDrawDelegate::CreateRaw(this, &FPerceptionRewindDebuggerExtension::OnDebugDraw, /*bGameFlag*/ false));
	GameDebugDrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateRaw(this, &FPerceptionRewindDebuggerExtension::OnDebugDraw, /*bGameFlag*/ true));
}

FPerceptionRewindDebuggerExtension::~FPerceptionRewindDebuggerExtension()
{
	UDebugDrawService::Unregister(GameDebugDrawHandle);
	UDebugDrawService::Unregister(EditorDebugDrawHandle);
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	if (UObjectInitialized())
	{
		StopDrawing();
	}
}

void FPerceptionRewindDebuggerExtension::Update(float DeltaTime, IRewindDebugger* RewindDebugger)
{
	using namespace PerceptionRewindDebuggerExtensionLocals;

	// IsPIESimulating is false while PIE is paused.
	if (!GRewindDraw || RewindDebugger == nullptr || RewindDebugger->IsPIESimulating() || RewindDebugger->GetRecordingDuration() == 0.0 || !IsRewindDebuggerTabOpen())
	{
		StopDrawing();
		return;
	}

	const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession();
	const FPerceptionTraceProvider* Provider = Session != nullptr ? Session->ReadProvider<FPerceptionTraceProvider>(FPerceptionTraceProvider::ProviderName) : nullptr;
	UWorld* World = RewindDebugger->GetWorldToVisualize();
	if (Provider == nullptr || World == nullptr)
	{
		StopDrawing();
		return;
	}

	// Every session has the provider; a recording without perception leaves the live overlay drawing.
	bool bHasData = false;
	FDrawKey Key;
	{
		TraceServices::FProviderReadScopeLock ReadScope(*Provider);
		bHasData = Provider->HasAnyData();
		Key.ScrubTime = RewindDebugger->GetScrubTime();
		Key.ChangeSerial = Provider->GetChangeSerial();
		Key.ParticipantSerial = Provider->GetParticipantSerial();
		Key.bDrawNoises = GRewindDrawNoises;
		Key.Provider = Provider;
	}
	if (!bHasData)
	{
		StopDrawing();
		return;
	}

	if (DrawWorld.Get() != World)
	{
		StopDrawing();
	}

	// Object lifetimes and names keep arriving while a session is analysed without moving the perception serials.
	const bool bAnalysisComplete = Session->IsAnalysisComplete();
	if (bAnalysisComplete && LastDrawKey.IsSet() && LastDrawKey.GetValue() == Key && DrawComponent.IsValid() && DrawComponent->IsRegistered())
	{
		return;
	}

	Draw(*World, *Provider, Key.ScrubTime);
	LastDrawKey = Key;
}

void FPerceptionRewindDebuggerExtension::AnalysisSessionClosed(IRewindDebugger* RewindDebugger)
{
	StopDrawing();
}

void FPerceptionRewindDebuggerExtension::Clear(IRewindDebugger* RewindDebugger)
{
	StopDrawing();
}

void FPerceptionRewindDebuggerExtension::StopDrawing()
{
	Labels.Reset();
	LastDrawKey.Reset();

	if (DrawComponent.IsValid() && DrawComponent->IsRegistered())
	{
		DrawComponent->UnregisterComponent();
	}
	DrawComponent.Reset();

	if (UWorld* World = DrawWorld.Get())
	{
		if (UPerceptionDebugDrawSubsystem* Subsystem = World->GetSubsystem<UPerceptionDebugDrawSubsystem>())
		{
			Subsystem->SetSuspended(false);
		}
		PerceptionRewindDebuggerExtensionLocals::InvalidateViewports(*World);
	}
	DrawWorld.Reset();
}

void FPerceptionRewindDebuggerExtension::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	if (World != nullptr && World == DrawWorld.Get())
	{
		StopDrawing();
	}
}

void FPerceptionRewindDebuggerExtension::OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController, bool bGameFlag)
{
	using namespace PerceptionRewindDebuggerExtensionLocals;

	if (!GRewindDraw || !GRewindDrawLabels || Labels.IsEmpty() || Canvas == nullptr || Canvas->SceneView == nullptr || Canvas->SceneView->Family == nullptr || GEngine == nullptr)
	{
		return;
	}

	// A view with both show flags broadcasts to both delegates; only the Editor one draws there.
	const FSceneViewFamily& Family = *Canvas->SceneView->Family;
	if (bGameFlag && Family.EngineShowFlags.As<FEditorShowFlags>().Editor)
	{
		return;
	}

	const UWorld* World = DrawWorld.Get();
	if (World == nullptr || Family.Scene == nullptr || Family.Scene->GetWorld() != World)
	{
		return;
	}

	UFont* Font = GEngine->GetSmallFont();
	const double LineHeight = Font->GetMaxCharHeight();
	for (const FOverlayLabel& Label : Labels)
	{
		const FVector Screen = Canvas->Project(Label.Location);
		if (Screen.Z <= 0.0)
		{
			continue;
		}

		const double X = Label.bAbove ? Screen.X : Screen.X + LabelOffsetPixels;
		double Y = Label.bAbove ? Screen.Y - LabelOffsetPixels - (Label.Lines.Num() + Label.StackedLines) * LineHeight : Screen.Y - 0.5 * LineHeight;
		for (const FString& Line : Label.Lines)
		{
			FCanvasTextItem TextItem(FVector2D(X, Y), FText::FromString(Line), Font, FLinearColor(Label.Color));
			TextItem.bCentreX = Label.bAbove;
			TextItem.bOutlined = true;
			TextItem.OutlineColor = FLinearColor::Black;
			Canvas->DrawItem(TextItem);
			Y += LineHeight;
		}
	}
}

void FPerceptionRewindDebuggerExtension::Draw(UWorld& World, const FPerceptionTraceProvider& Provider, double ScrubTime)
{
	using namespace PerceptionRewindDebuggerExtensionLocals;

	const TraceServices::IAnalysisSession* Session = IRewindDebugger::Instance()->GetAnalysisSession();
	const IGameplayProvider* GameplayProvider = FindGameplayProvider(Session);

	FOverlayFrame Frame;
	{
		TraceServices::FProviderReadScopeLock ReadScope(Provider);
		TOptional<TraceServices::FProviderReadScopeLock> GameplayReadScope;
		if (GameplayProvider != nullptr)
		{
			GameplayReadScope.Emplace(*GameplayProvider);
		}

		// With a debug target, the overlay keeps to the target entity and the components on it.
		IRewindDebugger* Debugger = IRewindDebugger::Instance();
		FObjectSelectedFilter IsSelected;
		if (Debugger->GetRootObjectId() != 0)
		{
			IsSelected = [Debugger, GameplayProvider](uint64 ObjectId)
			{
				if (Debugger->IsObjectCurrentlyDebugged(ObjectId))
				{
					return true;
				}
				const FObjectInfo* Info = GameplayProvider != nullptr ? GameplayProvider->FindObjectInfo(ObjectId) : nullptr;
				return Info != nullptr && Info->GetOuterUObjectId() != 0 && Debugger->IsObjectCurrentlyDebugged(Info->GetOuterUObjectId());
			};
		}
		BuildOverlayFrame(Provider, ScrubTime,
			[GameplayProvider, ScrubTime](uint64 ObjectId) { return IsAliveAt(GameplayProvider, ObjectId, ScrubTime); },
			[GameplayProvider](uint64 ObjectId) { return GetTracedObjectName(GameplayProvider, ObjectId); },
			Frame, GRewindDrawNoises, IsSelected);
	}
	for (const FNoiseRingDrawData& Ring : Frame.NoiseRings)
	{
		AppendNoiseRingDrawData(Ring, Frame.Lines, Frame.Markers);
	}
	for (const FNoiseRingDrawData& Pulse : Frame.HeardPulses)
	{
		AppendNoiseRingDrawData(Pulse, Frame.Lines, Frame.Markers);
	}

	if (!DrawComponent.IsValid())
	{
		DrawComponent.Reset(NewObject<UPerceptionDebugDrawComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		DrawComponent->SetIgnoreShowFlag(true);
	}
	if (!DrawComponent->IsRegistered())
	{
		DrawComponent->RegisterComponentWithWorld(&World);
		DrawWorld = &World;
		if (UPerceptionDebugDrawSubsystem* Subsystem = World.GetSubsystem<UPerceptionDebugDrawSubsystem>())
		{
			Subsystem->SetSuspended(true);
		}
	}

	Labels = MoveTemp(Frame.Labels);
	if (DrawComponent->SetDrawData(MoveTemp(Frame.Cones), MoveTemp(Frame.Volumes), MoveTemp(Frame.Lines), MoveTemp(Frame.Markers)))
	{
		InvalidateViewports(World);
	}
}

} // namespace UE::VersePerception::Editor
