// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerVLog.h"

#include "Common/ProviderLock.h"
#include "FindInBlueprintManager.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"
#include "IVisualLoggerProvider.h"
#include "LogVisualizerSettings.h"
#include "ObjectTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RewindDebuggerVLogSettings.h"
#include "SceneView.h"
#include "ToolMenus.h"
#include "VisualLogEntryRenderer.h"
#include "VLogRenderingActor.h"
#include "Debug/DebugDrawService.h"
#include "Editor/EditorEngine.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "TraceServices/Model/Frames.h"
#include "VisualLogger/VisualLoggerTraceDevice.h"
#include "Widgets/LogCategoryVerbositySelector.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerVLog"

namespace UE::RewindDebugger::VLog
{
const FName MenuSectionName("Visual Logger");

TAutoConsoleVariable<int32> CVarRewindDebuggerVLogUseActor(TEXT("a.RewindDebugger.VisualLogs.UseActor"), 0, TEXT("Use actor based debug renderer for visual logs"));

// When 1, live ImmediateRender bypasses the DebuggedObjectIds filter and renders every VLog entry regardless of whether its owner is selected in the RewindDebugger track tree.
// Intended to be driven from a future UI toggle; exposed as a CVar for now.
TAutoConsoleVariable<bool> CVarRewindDebuggerVLogRenderAllObjects(TEXT("a.RewindDebugger.VisualLogs.RenderAllObjects")
	, false
	, TEXT("When true, live immediate-render draws shapes for every VLog entry without filtering by the selected tracks."));
}

void FRewindDebuggerVLog::OnShowDebugInfo(UCanvas* Canvas, APlayerController* Player)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_OnShowDebugInfo);
	ScreenTextY = 60;
	if (IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		if (RewindDebugger->IsPIESimulating())
		{
			// make sure this is the primary view, when we are playing in PIE, so we don't clear ImmediateRenderQueue when this has been called on some other editor view.
			if (Canvas->SceneView->ViewActor)
			{
				for (FVisualLogEntry& Entry : ImmediateRenderQueue)
				{
					RenderLogEntry(Entry, Canvas);
				}

				ImmediateRenderQueue.SetNum(0);
			}
		}
		else
		{
			ObjectsVisited.Empty();
			if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
			{
				const double CurrentTraceTime = RewindDebugger->CurrentTraceTime();

				bool bFrameFound;
				TraceServices::FFrame CurrentFrame;
				{
					TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
					const TraceServices::IFrameProvider& FrameProvider = TraceServices::ReadFrameProvider(*Session);
					bFrameFound = FrameProvider.GetFrameFromTime(TraceFrameType_Game, CurrentTraceTime, CurrentFrame);
				}

				if (bFrameFound)
				{
					if (const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>("VisualLoggerProvider"))
					{
						TraceServices::FProviderReadScopeLock ProviderReadScope(*VisualLoggerProvider);
						AddLogEntries(RewindDebugger->GetDebuggedObjects(), CurrentFrame.StartTime, CurrentFrame.EndTime, VisualLoggerProvider, Canvas);
					}
				}
			}
		}
	}
}

FRewindDebuggerVLog::~FRewindDebuggerVLog()
{
	// FVisualLoggerTraceDevice is a singleton that outlives this extension, so leaving the
	// delegate bound would let the next Serialize call invoke into freed memory on teardown.
	FVisualLoggerTraceDevice::Get().ImmediateRenderDelegate.Unbind();

	UDebugDrawService::Unregister(DelegateHandle);

	if (const IRewindDebuggerModule* RewindDebuggerModule = FModuleManager::GetModulePtr<IRewindDebuggerModule>("RewindDebugger"))
	{
		if (UToolMenus* Menus = UToolMenus::Get())
		{
			if (UToolMenu* Menu = Menus->FindMenu(RewindDebuggerModule->GetMainToolbarName()))
			{
				Menu->RemoveSection(UE::RewindDebugger::VLog::MenuSectionName);
			}
		}
	}

	if (ToolMenuRegistrationHandle.IsValid())
	{
		UToolMenus::UnRegisterStartupCallback(ToolMenuRegistrationHandle);
	}
}

void FRewindDebuggerVLog::Initialize()
{
	ToolMenuRegistrationHandle = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([this]()
		{
			const IRewindDebuggerModule* RewindDebuggerModule = FModuleManager::GetModulePtr<IRewindDebuggerModule>("RewindDebugger");
			if (!ensure(RewindDebuggerModule))
			{
				return;
			}

			UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(RewindDebuggerModule->GetMainToolbarName());

			FToolMenuSection& AnalyzerSection = Menu->AddSection(UE::RewindDebugger::VLog::MenuSectionName, LOCTEXT("Visual Logger", "Visual Logger"));

			AnalyzerSection.AddSeparator("VisualLogger");

			AnalyzerSection.AddEntry(FToolMenuEntry::InitComboButton(
				"VLog Categories",
				FUIAction(),
				FNewToolMenuDelegate::CreateRaw(this, &FRewindDebuggerVLog::MakeCategoriesMenu),
				LOCTEXT("VLog Categories", "VLog Categories")
			));

			AnalyzerSection.AddEntry(FToolMenuEntry::InitComboButton(
				"VLog Level",
				FUIAction(),
				FNewToolMenuDelegate::CreateRaw(this, &FRewindDebuggerVLog::MakeLogLevelMenu),
				LOCTEXT("VLog Level", "VLog Level")));

			FToolMenuSection& RecordingSection = Menu->AddSection("Visual Logger Recording", LOCTEXT("Visual Logger", "Visual Logger"), FToolMenuInsert("RecordingControls", EToolMenuInsertType::After));
			RecordingSection.AddEntry(FToolMenuEntry::InitWidget(
				"Recording Log Verbosity",
				SNew(UE::RewindDebugger::SLogCategoryFilter),
				LOCTEXT("VLogRecordingVerbosityLevels", "VLog Recording Verbosity Levels")));
		}));

	FVisualLoggerTraceDevice& TraceDevice = FVisualLoggerTraceDevice::Get();
	ensure(!TraceDevice.ImmediateRenderDelegate.IsBound());
	TraceDevice.ImmediateRenderDelegate.BindRaw(this, &FRewindDebuggerVLog::ImmediateRender);

	DelegateHandle = UDebugDrawService::Register(TEXT("VirtualTextureResidency")/*TEXT("VisLog")*/, FDebugDrawDelegate::CreateRaw(this, &FRewindDebuggerVLog::OnShowDebugInfo));

	MonospaceFont = TStrongObjectPtr<UFont>(NewObject<UFont>(GetTransientPackage(), NAME_None, RF_Transient));
	MonospaceFont->FontCacheType = EFontCacheType::Runtime;
	MonospaceFont->RuntimeFontSource = ERuntimeFontSource::CoreStyleDefault;
	MonospaceFont->LegacyFontName = FName("Mono");
	MonospaceFont->LegacyFontSize = 9;
}

bool MatchCategoryFilters(const FName& CategoryName, ELogVerbosity::Type Verbosity)
{
	const URewindDebuggerVLogSettings& Settings = URewindDebuggerVLogSettings::Get();
	return Settings.DisplayCategories.Contains(CategoryName) && Verbosity <= Settings.DisplayVerbosity;
}

void FRewindDebuggerVLog::RenderLogEntry(const FVisualLogEntry& Entry, UCanvas* Canvas)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_RenderLogEntry);
	if (UE::RewindDebugger::VLog::CVarRewindDebuggerVLogUseActor.GetValueOnAnyThread())
	{
		// old actor based code path
		if (AVLogRenderingActor* RenderingActor = GetRenderingActor())
		{
			RenderingActor->AddLogEntry(Entry);
		}
	}
	else if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		UWorld* World = RewindDebugger->GetWorldToVisualize();
		FVisualLogEntryRenderer::RenderLogEntry(World, Entry, &MatchCategoryFilters, Canvas, GEngine->GetMediumFont(), MonospaceFont.Get(), ScreenTextY);
	}
}

void FRewindDebuggerVLog::ImmediateRender(const UObject* Object, const FVisualLogEntry& Entry)
{
#if OBJECT_TRACE_ENABLED
	if (UE::RewindDebugger::VLog::CVarRewindDebuggerVLogRenderAllObjects.GetValueOnAnyThread())
	{
		ImmediateRenderQueue.Add(Entry);
		return;
	}

	const uint64 ObjectId = FObjectTrace::GetObjectId(Object);
	if (DebuggedObjectIds.Contains(ObjectId))
	{
		ImmediateRenderQueue.Add(Entry);
	}
#endif
}

bool FRewindDebuggerVLog::IsCategoryActive(const FName& Category)
{
	URewindDebuggerVLogSettings& Settings = URewindDebuggerVLogSettings::Get();
	return Settings.DisplayCategories.Contains(Category);
}

void FRewindDebuggerVLog::ToggleCategory(const FName& Category)
{
	URewindDebuggerVLogSettings::Get().ToggleCategory(Category);

}

ELogVerbosity::Type FRewindDebuggerVLog::GetMinLogVerbosity()
{
	return static_cast<ELogVerbosity::Type>(URewindDebuggerVLogSettings::Get().DisplayVerbosity);
}

void FRewindDebuggerVLog::SetMinLogVerbosity(ELogVerbosity::Type Value)
{
	URewindDebuggerVLogSettings::Get().SetMinVerbosity(Value);

}

void FRewindDebuggerVLog::MakeLogLevelMenu(UToolMenu* Menu) const
{
	FToolMenuSection& Section = Menu->AddSection("Levels");

	for (ELogVerbosity::Type LogVerbosityLevel = ELogVerbosity::All; LogVerbosityLevel > 0; LogVerbosityLevel = static_cast<ELogVerbosity::Type>(LogVerbosityLevel - 1))
	{
		FString Name = ToString(LogVerbosityLevel);
		FText Label(FText::FromString(Name));

		Section.AddMenuEntry(FName(Name),
			Label,
			FText(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([LogVerbosityLevel, this]() { SetMinLogVerbosity(LogVerbosityLevel); }),
				FCanExecuteAction(),
				FGetActionCheckState::CreateLambda([LogVerbosityLevel, this]() { return GetMinLogVerbosity() == LogVerbosityLevel ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			),
			EUserInterfaceActionType::Check
		);
	}
}

void FRewindDebuggerVLog::MakeCategoriesMenu(UToolMenu* Menu) const
{
	FToolMenuSection& Section = Menu->AddSection("Categories");
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();

	if (const TraceServices::IAnalysisSession* Session = RewindDebugger ? RewindDebugger->GetAnalysisSession() : nullptr)
	{
		if (const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>("VisualLoggerProvider"))
		{
			// Cache category names under a tight lock scope
			TArray<FName> Categories;
			{
				TraceServices::FProviderReadScopeLock ProviderReadScope(*VisualLoggerProvider);
				VisualLoggerProvider->EnumerateCategories([&Categories](const FName& Category)
					{
						Categories.Add(Category);
					});
			}

			// Build menu entries outside the lock
			for (const FName& Category : Categories)
			{
				const FText CategoryAsText = FText::FromName(Category);
				Section.AddMenuEntry(Category,
					CategoryAsText,
					FText::Format(LOCTEXT("CategoryDesc", "Enable/Disable {0} category"), CategoryAsText),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([Category, this]() { ToggleCategory(Category); }),
						FCanExecuteAction(),
						FGetActionCheckState::CreateLambda([Category, this]() { return IsCategoryActive(Category) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					),
					EUserInterfaceActionType::ToggleButton
				);
			}
		}
	}
}

void FRewindDebuggerVLog::AddLogEntries(const TArray<TSharedPtr<FDebugObjectInfo>>& Components, float StartTime, float EndTime, const IVisualLoggerProvider* VisualLoggerProvider, UCanvas* Canvas)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_AddLogEntries);
	for (const TSharedPtr<FDebugObjectInfo>& ComponentInfo : Components)
	{
		const uint64 ObjectId = ComponentInfo->GetUObjectId();
		if (!ObjectsVisited.Contains(ObjectId))
		{
			ObjectsVisited.Add(ObjectId);
			VisualLoggerProvider->ReadVisualLogEntryTimeline(ObjectId, [this, StartTime, EndTime, Canvas](const IVisualLoggerProvider::VisualLogEntryTimeline& TimelineData)
				{
					TimelineData.EnumerateEvents(StartTime, EndTime, [this, StartTime, EndTime, Canvas](double InStartTime, double InEndTime, uint32 InDepth, const FVisualLogEntry& LogEntry)
						{
							if (InStartTime >= StartTime && InStartTime <= EndTime)
							{
								RenderLogEntry(LogEntry, Canvas);
							}
							return TraceServices::EEventEnumerate::Continue;
						});
				});
		}

		AddLogEntries(ComponentInfo->Children, StartTime, EndTime, VisualLoggerProvider, Canvas);
	}
}

AVLogRenderingActor* FRewindDebuggerVLog::GetRenderingActor()
{
	if (!VLogActor.IsValid())
	{
		UEditorEngine* EditorEngine = Cast<UEditorEngine>(GEngine);
		if (GIsEditor && EditorEngine && EditorEngine->PlayWorld)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags |= RF_Transient;
			VLogActor = EditorEngine->PlayWorld->SpawnActor<AVLogRenderingActor>(SpawnParameters);
		}
	}
	return VLogActor.Get();
}

void FRewindDebuggerVLog::Update(float DeltaTime, IRewindDebugger* RewindDebugger)
{
}

void FRewindDebuggerVLog::CollectDebuggedObjectIds(const TArray<TSharedPtr<FDebugObjectInfo>>& Objects)
{
	// Matches the traversal in AddLogEntries so the live ImmediateRender filter covers the same tree
	// the replay path renders, including child components.
	for (const TSharedPtr<FDebugObjectInfo>& Object : Objects)
	{
		if (Object->Id.IsSet())
		{
			DebuggedObjectIds.Push(Object->GetUObjectId());
		}
		CollectDebuggedObjectIds(Object->Children);
	}
}

void FRewindDebuggerVLog::OnTrackListChanged(IRewindDebugger* RewindDebugger)
{
	DebuggedObjectIds.Reset();
	CollectDebuggedObjectIds(RewindDebugger->GetDebuggedObjects());
}

#undef LOCTEXT_NAMESPACE
