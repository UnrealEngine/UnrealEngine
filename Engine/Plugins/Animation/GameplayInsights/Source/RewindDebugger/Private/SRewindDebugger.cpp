// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SRewindDebugger.h"
#include "Common/ProviderLock.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IGameplayProvider.h"
#include "Insights/IUnrealInsightsModule.h"
#include "IRewindDebuggerTrackCreator.h"
#include "Kismet2/DebuggerCommands.h"
#include "LocalizationDescriptor.h"
#include "Modules/ModuleManager.h"
#include "ObjectTrace.h"
#include "RewindDebugger.h"
#include "RewindDebuggerCommands.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerModule.h"
#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"
#include "RewindDebuggerSettings.h"
#include "RewindDebuggerStyle.h"
#include "RewindDebuggerWorldNaming.h"
#include "Selection.h"
#include "SSimpleTimeSlider.h"
#include "StatusBarSubsystem.h"
#include "StructUtils/InstancedStruct.h"
#include "Styling/SlateIconFinder.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/SConnectionStatusBar.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SRewindDebugger"

SRewindDebugger::SRewindDebugger()
	: ViewRange(0, 10)
	, Commands(FRewindDebuggerCommands::Get())
	, Settings(URewindDebuggerSettings::Get())
{
}

SRewindDebugger::~SRewindDebugger()
{
}

void SRewindDebugger::TrackCursor(const bool bReverse)
{
	const float ScrubTime = ScrubTimeAttribute.Get();
	TRange<double> CurrentViewRange = ViewRange;
	const float ViewSize = CurrentViewRange.GetUpperBoundValue() - CurrentViewRange.GetLowerBoundValue();

	static constexpr double LeadingEdgeSize = 0.05;
	static constexpr double TrailingEdgeThreshold = 0.01;

	if (bReverse)
	{
		// playing in reverse (cursor moving left)
		if (ScrubTime < CurrentViewRange.GetLowerBoundValue() + ViewSize * LeadingEdgeSize)
		{
			CurrentViewRange.SetLowerBound(ScrubTime - ViewSize * LeadingEdgeSize);
			CurrentViewRange.SetUpperBound(CurrentViewRange.GetLowerBoundValue() + ViewSize);
		}
		if (ScrubTime > CurrentViewRange.GetUpperBoundValue() + ViewSize * TrailingEdgeThreshold)
		{
			CurrentViewRange.SetUpperBound(ScrubTime);
			CurrentViewRange.SetLowerBound(CurrentViewRange.GetUpperBoundValue() - ViewSize);
		}
	}
	else
	{
		// playing normally or recording (cursor moving right)
		if (ScrubTime > CurrentViewRange.GetUpperBoundValue() - ViewSize * LeadingEdgeSize)
		{
			CurrentViewRange.SetUpperBound(ScrubTime + ViewSize * LeadingEdgeSize);
			CurrentViewRange.SetLowerBound(CurrentViewRange.GetUpperBoundValue() - ViewSize);
		}
		if (ScrubTime < CurrentViewRange.GetLowerBoundValue() - ViewSize * TrailingEdgeThreshold)
		{
			CurrentViewRange.SetLowerBound(ScrubTime);
			CurrentViewRange.SetUpperBound(CurrentViewRange.GetLowerBoundValue() + ViewSize);
		}
	}

	SetViewRange(CurrentViewRange);
}

void SRewindDebugger::CenterView(const double Time)
{
	const double ViewSize = ViewRange.GetUpperBoundValue() - ViewRange.GetLowerBoundValue();
	const double HalfViewSize = ViewSize * 0.5;
	SetViewRange(TRange<double>(Time - HalfViewSize, Time + HalfViewSize));
}

void SRewindDebugger::SetViewRange(TRange<double> NewRange)
{
	ViewRange = NewRange;
	OnViewRangeChanged.ExecuteIfBound(NewRange);
}

void SRewindDebugger::ToggleHideTrackType(const FName& TrackType)
{
	const int32 Index = Settings.HiddenTrackTypes.Find(TrackType);

	if (Index >= 0)
	{
		Settings.HiddenTrackTypes.RemoveAtSwap(Index);
	}
	else
	{
		Settings.HiddenTrackTypes.Add(TrackType);
	}
	RefreshTracks();
}

bool SRewindDebugger::ShouldHideTrackType(const FName& TrackType) const
{
	return Settings.HiddenTrackTypes.Contains(TrackType);
}

void SRewindDebugger::ToggleDisplayEmptyTracks()
{
	Settings.bShowEmptyObjectTracks = !Settings.bShowEmptyObjectTracks;
	RefreshTracks();
}

bool SRewindDebugger::ShouldDisplayEmptyTracks() const
{
	return Settings.bShowEmptyObjectTracks;
}

void SRewindDebugger::SortObjectsByName()
{
	Settings.ObjectTrackSortMode = ERewindDebuggerObjectSortMode::Name;
	ForceRefreshTracks.ExecuteIfBound();
}

bool SRewindDebugger::ShouldSortObjectsByName() const
{
	return Settings.ObjectTrackSortMode == ERewindDebuggerObjectSortMode::Name;
}

void SRewindDebugger::SortObjectsByTime()
{
	Settings.ObjectTrackSortMode = ERewindDebuggerObjectSortMode::Time;
	ForceRefreshTracks.ExecuteIfBound();
}

bool SRewindDebugger::ShouldSortObjectsByTime() const
{
	return Settings.ObjectTrackSortMode == ERewindDebuggerObjectSortMode::Time;
}

FReply SRewindDebugger::OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const FInputChord KeyEventAsInputChord = FInputChord(InKeyEvent.GetKey(), EModifierKey::FromBools(InKeyEvent.IsControlDown(), InKeyEvent.IsAltDown(), InKeyEvent.IsShiftDown(), InKeyEvent.IsCommandDown()));
	FReply Reply = FReply::Unhandled();

	// Handle Rewind Debugger VCR Commands
	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		Reply = FReply::Handled();
	}

	// Prevent bubbling up shortcut for "ReversePlay"
	if (Commands.ReversePlay->HasDefaultChord(KeyEventAsInputChord) && !IsPIESimulating.Get())
	{
		Reply = FReply::Handled();
	}

	return Reply;
}

/** @return The copy of an editor world object in the play world, found by its path there, or nullptr. The first client of a multi-client session. */
static const UObject* FindPlayWorldCounterpart(const UObject& InEditorObject)
{
	for (const FWorldContext& WorldContext : GEditor->GetWorldContexts())
	{
		if (WorldContext.WorldType == EWorldType::PIE && !WorldContext.RunAsDedicated)
		{
			FSoftObjectPath PlayPath(&InEditorObject);
			PlayPath.FixupForPIE(WorldContext.PIEInstance);
			return PlayPath.ResolveObject();
		}
	}
	return nullptr;
}

void SRewindDebugger::SetDebuggedObject(const UObject* Object)
{
	// Spawned actors have a "RewindDebugger: " prefix on their label
	const AActor* Actor = Cast<AActor>(Object);
	FString ObjectName;
	if (Actor != nullptr && Actor->GetActorLabel().StartsWith("RewindDebugger: "))
	{
		ObjectName = Actor->GetActorLabel();
		ObjectName.RemoveFromStart("RewindDebugger: ");
	}
	else
	{
		ObjectName = Object->GetName();
	}

	// With a play session running in its own window, the picker takes clicks in the level editor viewport, so an editor
	// world object stands for its play copy. Without one, the name is all that can stand for it.
	const UObject* Target = Object;
	const UWorld* World = Object->GetWorld();
	if (GEditor->PlayWorld != nullptr && World != nullptr && World->WorldType == EWorldType::Editor)
	{
		Target = FindPlayWorldCounterpart(*Object);
		Actor = Cast<AActor>(Target);
		if (Target == nullptr)
		{
			SetDebuggedObjectIdentity(RewindDebugger::FObjectId(), ObjectName);
			return;
		}
	}

	// An object that entered play before the recording started has no record in it: that went out with the channel off, and
	// recording start re-emits network identities only. A moving actor is recorded again with its next transform, an entity
	// is not, and an unrecorded object cannot resolve to a track. An actor goes through the trace filter as an actor, as its
	// own lifetime tracing does, so one it excludes is not given a lifetime that is never closed.
	FRewindDebugger* RewindDebugger = FRewindDebugger::Instance();
	if (RewindDebugger != nullptr && RewindDebugger->IsRecordingLocalSession())
	{
		if (Actor != nullptr)
		{
			TRACE_OBJECT_LIFETIME_BEGIN(Actor);
		}
		else
		{
			TRACE_OBJECT_LIFETIME_BEGIN(Target);
		}
	}

	// Picking in the viewport hands over the object itself, so the selection can be pinned to it rather than to everything sharing its name.
	SetDebuggedObjectIdentity(RewindDebugger::FObjectId(FObjectTrace::GetObjectId(Target)), ObjectName);
}

void SRewindDebugger::SetDebuggedObjectIdentity(const RewindDebugger::FObjectId InObjectId, const FString& InObjectName)
{
	// An unset id still replaces the previous identity, so the new name cannot resolve to the old pick.
	if (FRewindDebugger* RewindDebugger = FRewindDebugger::Instance())
	{
		RewindDebugger->SetRootObjectIdentity(InObjectId);
	}

	// Published last: writing the name is what reaches FRewindDebugger and rebuilds the selection.
	// The property broadcasts on every write, so re-publishing an identical name still applies the new identity.
	DebuggedObjectName.Set(InObjectName);
}

TSharedRef<SWidget> SRewindDebugger::MakeObjectSelectionMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddSearchWidget();

	// Menu entry for each actor selected in the scene
	MenuBuilder.BeginSection("From Selection Section", LOCTEXT("FromSelection", "From Scene Selection"));

	TArray<AActor*> SelectedActors;
	GEditor->GetSelectedActors()->GetSelectedObjects(SelectedActors);
	if (SelectedActors.Num() > 0)
	{
		for (AActor* SelectedActor : SelectedActors)
		{
			FText SelectedLabel = FText::FromString(SelectedActor->GetActorLabel());
			FSlateIcon ActorIcon = FSlateIconFinder::FindIconForClass(SelectedActors[0]->GetClass());

			MenuBuilder.AddMenuEntry(SelectedLabel, FText(), ActorIcon, FExecuteAction::CreateLambda([this, SelectedActor] {
				FSlateApplication::Get().DismissAllMenus();
				SetDebuggedObject(SelectedActor);
				}));
		}
	}
	else
	{
		MenuBuilder.AddMenuEntry(LOCTEXT("No scene selection", "No scene selection"),
			LOCTEXT("SceneSelectionToolTip", "If you select an object in the scene, then it will be listed here"),
			FSlateIcon(),
			FUIAction(FExecuteAction(),
				FCanExecuteAction::CreateLambda([]() {return false; })));
	}
	MenuBuilder.EndSection();

	// Menu entry for each object with recorded data in the scene
	MenuBuilder.BeginSection("From Recording Section", LOCTEXT("FromRecording", "From Recording:"));

	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		if (const TraceServices::IAnalysisSession* Session = RewindDebugger->GetAnalysisSession())
		{
			const IGameplayProvider* GameplayProvider = Session->ReadProvider<IGameplayProvider>(IGameplayProvider::ProviderName);
			if (GameplayProvider)
			{
				// Gather allowed type names from settings outside the provider lock
				TArray<FString> AllowedTypeNames;
	
				const URewindDebuggerProjectSettings* ProjectSettings = GetDefault<URewindDebuggerProjectSettings>();
				Algo::Transform(ProjectSettings->SelectorAllowedTypes, AllowedTypeNames, [](const FSoftClassPath& Path) { return Path.ToString(); });
				Algo::Transform(ProjectSettings->SelectorAllowedStructTypes, AllowedTypeNames, [](const FInstancedStruct& Type) { return GetPathNameSafe(Type.GetScriptStruct()); });
	
				const URewindDebuggerSettings* UserSettings = GetDefault<URewindDebuggerSettings>();
				Algo::Transform(UserSettings->SelectorAllowedTypes, AllowedTypeNames, [](const FSoftClassPath& Path) { return Path.ToString(); });
				Algo::Transform(UserSettings->SelectorAllowedStructTypes, AllowedTypeNames, [](const FInstancedStruct& Type) { return GetPathNameSafe(Type.GetScriptStruct()); });
	
				// Cache object data from provider under a tight lock scope
				struct FCachedObjectEntry
				{
					RewindDebugger::FObjectId Id;
					FString Name;
					FText Label;
					FSlateIcon Icon;
				};
				TArray<FCachedObjectEntry> CachedObjects;
	
				{
					TraceServices::FProviderReadScopeLock ProviderReadScope(*GameplayProvider);
	
					TArray<const uint64> AllowedTypeIds;
					AllowedTypeIds.Reserve(AllowedTypeNames.Num());
					for (const FString& AllowedTypeName : AllowedTypeNames)
					{
						if (const FClassInfo* ClassInfo = GameplayProvider->FindClassInfo(*AllowedTypeName))
						{
							AllowedTypeIds.AddUnique(ClassInfo->Id);
						}
					}
	
					auto IsClassOrChildOfAllowed = [&AllowedTypeIds, GameplayProvider](const uint64 ClassId)
						{
							if (AllowedTypeIds.Num() > 0)
							{
								for (const uint64 AllowedTypeId : AllowedTypeIds)
								{
									if (GameplayProvider->IsSubClassOf(ClassId, AllowedTypeId))
									{
										return true;
									}
								}
								return false;
							}
	
							// Allow everything if allowed class list is not used
							return true;
						};
	
					GameplayProvider->EnumerateObjects([&CachedObjects, GameplayProvider, &IsClassOrChildOfAllowed](const FObjectInfo& ObjectInfo)
						{
							if (!IsClassOrChildOfAllowed(ObjectInfo.ClassId))
							{
								return;
							}
	
						// Copies from every world are listed together, so clients are spelled out as well as servers.
						// An untraced name is skipped rather than published empty: an empty name resolves to nothing in FRewindDebugger.
						if (ObjectInfo.Name == nullptr)
						{
							return;
						}

						const FString ObjectName = ObjectInfo.Name;
						CachedObjects.Add({
							ObjectInfo.GetId(),
							ObjectName,
							UE::RewindDebugger::QualifyNameWithWorld(
								ObjectName,
								GameplayProvider->FindWorldInfoFromObject(ObjectInfo.GetUObjectId()),
								UE::RewindDebugger::EWorldQualification::ServersAndClients),
							GameplayProvider->FindIconForClass(ObjectInfo.ClassId) });
						});
				}
	
				// Build menu entries outside the lock
				for (const FCachedObjectEntry& Entry : CachedObjects)
				{
					const FText SelectedLabel = Entry.Label;
	
					MenuBuilder.AddMenuEntry(SelectedLabel, FText(), Entry.Icon, FExecuteAction::CreateLambda([this, Id = Entry.Id, Name = Entry.Name]()
						{
							FSlateApplication::Get().DismissAllMenus();
							SetDebuggedObjectIdentity(Id, Name);
						}));
				}
			}
		}
		else
		{
			MenuBuilder.AddMenuEntry(LOCTEXT("No recording loaded", "No recording loaded"),
				LOCTEXT("NoRecordingToolTip", "Start or load a recording, and the recorded actors will be listed here"),
				FSlateIcon(),
				FUIAction(FExecuteAction(),
					FCanExecuteAction::CreateLambda([]() {return false; })));
		}

	}

	return MenuBuilder.MakeWidget();
}

void SRewindDebugger::Construct(const FArguments& InArgs, TSharedRef<FUICommandList> InCommandList, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const TSharedPtr<SWindow>& ConstructUnderWindow)
{
	ForceRefreshTracks = InArgs._ForceRefreshTracks;
	OnScrubPositionChanged = InArgs._OnScrubPositionChanged;
	OnViewRangeChanged = InArgs._OnViewRangeChanged;
	OnTrackSelectionChanged = InArgs._OnTrackSelectionChanged;
	BuildTrackContextMenu = InArgs._BuildTrackContextMenu;
	TrackTypesAttribute = InArgs._TrackTypes;
	ScrubTimeAttribute = InArgs._ScrubTime;
	Tracks = InArgs._Tracks;
	TraceTime.Initialize(InArgs._TraceTime);
	RecordingDuration.Initialize(InArgs._RecordingDuration);
	DebuggedObjectName.Initialize(InArgs._DebuggedObjectName);
	IsPIESimulating = InArgs._IsPIESimulating;
	CommandList = InCommandList;

	TrackFilterBox = SNew(SSearchBox).HintText(LOCTEXT("Filter Tracks", "Filter Tracks")).OnTextChanged_Lambda([this](const FText&)
		{
			RefreshTracks();
		});

	const TSharedPtr<SScrollBar> ScrollBar = SNew(SScrollBar);
	const FToolMenuContext ToolMenuContext(CommandList);

	TrackTreeView = SNew(SRewindDebuggerTrackTree)
		.ExternalScrollBar(ScrollBar)
		.OnExpansionChanged_Lambda([this]()
			{
				if (!bInExpansionChanged)
				{
					TGuardValue<bool> ExpansionChangedGuard(bInExpansionChanged, true);
					TimelinesView->RestoreExpansion();
				}
			})
		.OnScrolled_Lambda([this](double ScrollOffset) { TimelinesView->ScrollTo(ScrollOffset); })
		.Tracks(InArgs._Tracks)
		.OnMouseButtonDoubleClick(InArgs._OnTrackDoubleClicked)
		.OnContextMenuOpening(this, &SRewindDebugger::OnContextMenuOpening)
		.OnSelectionChanged_Lambda(
			[this](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedItem, ESelectInfo::Type SelectInfo)
			{
				if (!bInSelectionChanged)
				{
					TGuardValue<bool> SelectionChangedGuard(bInSelectionChanged, true);
					TimelinesView->SetSelection(SelectedItem);
					OnSelectedTrackChanged(SelectedItem, SelectInfo);
				}
			});

	TimelinesView = SNew(SRewindDebuggerTimelines)
		.ExternalScrollbar(ScrollBar)
		.OnExpansionChanged_Lambda(
			[this]()
			{
				if (!bInExpansionChanged)
				{
					TGuardValue<bool> ExpansionChangedGuard(bInExpansionChanged, true);
					TrackTreeView->RestoreExpansion();
				}
			})
		.OnScrolled_Lambda([this](double ScrollOffset) { TrackTreeView->ScrollTo(ScrollOffset); })
		.Tracks(InArgs._Tracks)
		.ViewRange_Lambda([this]() {return ViewRange; })
		.ClampRange_Lambda(
			[this]()
			{
				return TRange<double>(0.0f, RecordingDuration.Get());
			})
		.OnViewRangeChanged(this, &SRewindDebugger::SetViewRange)
		.ScrubPosition(ScrubTimeAttribute)
		.OnScrubPositionChanged_Lambda(
			[this](double NewScrubTime, bool bIsScrubbing)
			{
				OnScrubPositionChanged.ExecuteIfBound(NewScrubTime, bIsScrubbing);
			})
		.OnSelectionChanged_Lambda(
			[this](TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedItem, ESelectInfo::Type SelectInfo)
			{
				if (!bInSelectionChanged)
				{
					TGuardValue<bool> SelectionChangedGuard(bInSelectionChanged, true);
					TrackTreeView->SetSelection(SelectedItem);
					OnSelectedTrackChanged(SelectedItem, SelectInfo);
				}
			});

	TSharedPtr<SWidget> StatusBarWidget = SNullWidget::NullWidget;

#if WITH_TRACE_BASED_DEBUGGERS
	using namespace UE::RewindDebugger;
	using namespace UE::TraceBasedDebuggers;
	if (const TSharedPtr<FRemoteSessionsManager> RemoteSessionManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager())
	{
		// Add status bar for connection statistics updates
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor ? GEditor->GetEditorSubsystem<UStatusBarSubsystem>() : nullptr)
		{
			using namespace UE::Editor::Toolbars;
			constexpr ECreateStatusBarOptions StatusBarOptions =
				ECreateStatusBarOptions::HideContentBrowser
				| ECreateStatusBarOptions::HideOutputLog
				| ECreateStatusBarOptions::HideSourceControl;

			StatusBarWidget = StatusBarSubsystem->MakeStatusBarWidget(FRewindDebuggerModule::MainStatusBarName, ConstructUnderMajorTab, StatusBarOptions);

			const FName StatusBarToolbarID = FName(FRewindDebuggerModule::MainStatusBarName.ToString() + TEXT(".Toolbar"));
			if (UToolMenu* StatusToolBarMenu = UToolMenus::Get()->ExtendMenu(StatusBarToolbarID))
			{
				FToolMenuSection& ConnectionStatusSection = StatusToolBarMenu->AddSection("ConnectionStatus");

				constexpr bool bNoIndent = true;
				constexpr bool bSearchable = false;
				ConnectionStatusSection.AddEntry(FToolMenuEntry::InitWidget("ConnectionStatusBar"
					, SNew(SConnectionStatusBar, UE::RewindDebugger::DebuggerGuid, RemoteSessionManager.ToSharedRef())
					, FText::GetEmpty()
					, bNoIndent
					, bSearchable));
			}
		}
	}
#endif // WITH_TRACE_BASED_DEBUGGERS

	const TSharedRef<SWidget> ToolBar = UToolMenus::Get()->GenerateWidget(FRewindDebuggerModule::MainToolBarName, ToolMenuContext);
	const TSharedRef<SWidget> RightToolBar = UToolMenus::Get()->GenerateWidget(FRewindDebuggerModule::RightToolBarName, ToolMenuContext);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().MaxHeight(48)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.FillWidth(1.f)
				[
					ToolBar
				]
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Right)
				.AutoWidth()
				[
					RightToolBar
				]
			]
		]
				+ SVerticalBox::Slot().FillHeight(1.0)
				[
					SNew(SSplitter)
						+ SSplitter::Slot().MinSize(280).Value(0)
						[
							SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(SHorizontalBox)
										+ SHorizontalBox::Slot().FillWidth(1.0f)
										[
											// SNew(SRewindDebuggerTargetSelector)
											SNew(SComboButton)
												.OnGetMenuContent(this, &SRewindDebugger::MakeObjectSelectionMenu)
												.ButtonContent()
												[
													SNew(SHorizontalBox)
														+ SHorizontalBox::Slot().AutoWidth().Padding(3)
														[
															SNew(SImage)
																.Image_Lambda([this]
																	{
																		if (Tracks != nullptr && Tracks->Num() > 0)
																		{
																			return (*Tracks)[0]->GetIcon().GetIcon();
																		}

																		return FSlateIconFinder::FindIconForClass(AActor::StaticClass()).GetIcon();
																	}
																)
														]
														+ SHorizontalBox::Slot().Padding(3)
														[
															SNew(STextBlock)
																.Text_Lambda([this]()
																	{
																		if (Tracks == nullptr || Tracks->Num() == 0)
																		{
																			return LOCTEXT("Select Actor", "Debug Target Actor");
																		}

																		FText ReadableName = (*Tracks)[0]->GetDisplayName();
#if OBJECT_TRACE_ENABLED
																		const RewindDebugger::FObjectId ObjectId = (*Tracks)[0]->GetAssociatedObjectId();

																		if (UObject* Object = FObjectTrace::GetObjectFromId(ObjectId.GetMainId()))
																		{
																			if (const AActor* Actor = Cast<AActor>(Object))
																			{
																				ReadableName = FText::FromString(Actor->GetActorLabel());
																			}
																		}
#endif // OBJECT_TRACE_ENABLED
																		return ReadableName;
																	})
														]
												]
										]
										+ SHorizontalBox::Slot().AutoWidth().HAlign(HAlign_Right)
										[
											SNew(SButton)
												.ButtonStyle(FAppStyle::Get(), "SimpleButton")
												.OnClicked(this, &SRewindDebugger::OnSelectActorClicked)
												.ToolTipText(LOCTEXT("SelectActorTooltip", "Select Target Actor in Scene"))
												[
													SNew(SImage)
														.Image(FRewindDebuggerStyle::Get().GetBrush("RewindDebugger.SelectActor"))
												]
										]
										+ SHorizontalBox::Slot().AutoWidth()
										[
											SNew(SComboButton)
												.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
												.OnGetMenuContent(this, &SRewindDebugger::MakeFilterMenu)
												.ButtonContent()
												[
													SNew(SImage)
														.Image(FAppStyle::Get().GetBrush("Icons.Filter"))
												]
										]
								]
								+ SVerticalBox::Slot().FillHeight(1.0f)
								[
									TrackTreeView.ToSharedRef()
								]
						]
						+ SSplitter::Slot()
						[
							SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(SSimpleTimeSlider)
										.DesiredSize({ 100,24 })
										.ClampRangeHighlightSize(0.15f)
										.ClampRangeHighlightColor(FLinearColor::Red.CopyWithNewOpacity(0.5f))
										.ScrubPosition(ScrubTimeAttribute)
										.ViewRange_Lambda([this]() { return ViewRange; })
										.OnViewRangeChanged(this, &SRewindDebugger::SetViewRange)
										.ClampRange_Lambda(
											[this]()
											{
												return TRange<double>(0.0f, RecordingDuration.Get());
											})
										.OnScrubPositionChanged_Lambda(
											[this](double NewScrubTime, bool bIsScrubbing)
											{
												if (bIsScrubbing)
												{
													OnScrubPositionChanged.ExecuteIfBound(NewScrubTime, bIsScrubbing);
												}
											})
								]
								+ SVerticalBox::Slot().FillHeight(1.0f)
								[
									SNew(SOverlay)
										+ SOverlay::Slot()
										[
											TimelinesView.ToSharedRef()
										]
										+ SOverlay::Slot().HAlign(HAlign_Right)
										[
											ScrollBar.ToSharedRef()
										]
								]
						]
				]
				+ SVerticalBox::Slot()
				.Padding(0.0f, 2.0f, 0.0f, 0.0f)
				.AutoHeight()
				[
					StatusBarWidget.ToSharedRef()
				]
		];
}

// An untagged track is either named after its type or a nested row that follows the hidden type above it.
static bool IsTrackTypeHidden(const RewindDebugger::FRewindDebuggerTrack& Track, const TArray<FName>& FilteredTrackTypes, const bool bParentTypeHidden)
{
	const FName TaggedType = Track.GetTrackTypeName();
	return TaggedType.IsNone()
		? bParentTypeHidden || FilteredTrackTypes.Contains(Track.GetName())
		: FilteredTrackTypes.Contains(TaggedType);
}

bool FilterTrack(const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Track,
	const FString& FilterString,
	const bool bRemoveNoData,
	const TArray<FName>& FilteredTrackTypes,
	const bool bParentFilterPassed = false,
	const bool bParentTypeHidden = false)
{
	using namespace RewindDebugger;

	// No need to test for UI filtering if track is hidden for any other reason
	if (Track->HasAnyFlags(ETrackHiddenFlags::AnyFlag & ~ETrackHiddenFlags::HiddenByUI))
	{
		return false;
	}

	// A row shows the data of a child hidden by code, so it hides with that child's type while its other children keep their own.
	// Such a row is also named after that child, so its name does not stand for a type.
	bool bPresentsChild = false;
	bool bPresentedTypeHidden = false;
	Track->IterateSubTracks([&bPresentsChild, &bPresentedTypeHidden, &FilteredTrackTypes, bParentTypeHidden](const TSharedPtr<FRewindDebuggerTrack>& ChildTrack)
		{
			if (ChildTrack->HasAnyFlags(ETrackHiddenFlags::HiddenByCode))
			{
				bPresentsChild = true;
				bPresentedTypeHidden |= IsTrackTypeHidden(*ChildTrack, FilteredTrackTypes, bParentTypeHidden);
			}
		});
	const bool bTypeHidden = bPresentsChild ? bParentTypeHidden : IsTrackTypeHidden(*Track, FilteredTrackTypes, bParentTypeHidden);

	const bool bStringFilterEmpty = FilterString.IsEmpty();
	const bool bStringFilterPassed = bParentFilterPassed || bStringFilterEmpty || Track->GetDisplayName().ToString().Contains(FilterString);

	const bool bThisFilterPassed = (!bStringFilterEmpty && bStringFilterPassed);

	bool bAnyChildVisible = false;
	Track->IterateSubTracks([&bAnyChildVisible, bThisFilterPassed, bTypeHidden, &FilterString, bRemoveNoData, &FilteredTrackTypes]
		(const TSharedPtr<FRewindDebuggerTrack>& ChildTrack)
		{
			const bool bChildIsVisible = FilterTrack(ChildTrack, FilterString, bRemoveNoData, FilteredTrackTypes, bThisFilterPassed, bTypeHidden);
			bAnyChildVisible |= bChildIsVisible;
		});

	// A row hidden for its type stays when a child of another type is shown, since the row is that child's only path into the tree.
	const bool bVisible = bAnyChildVisible || (!bTypeHidden && !bPresentedTypeHidden && (!bRemoveNoData || Track->HasDebugData()) && bStringFilterPassed);
	if (bVisible)
	{
		Track->UnsetHiddenFlag(ETrackHiddenFlags::HiddenByUI);
	}
	else
	{
		Track->SetHiddenFlag(ETrackHiddenFlags::HiddenByUI);
	}

	return Track->IsVisible();
}

void SRewindDebugger::RefreshTracks()
{
	bTracksRefreshPending = true;
}

void SRewindDebugger::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (bTracksRefreshPending)
	{
		bTracksRefreshPending = false;
		RebuildTrackTrees();
	}
}

void SRewindDebugger::RebuildTrackTrees()
{
	if (Tracks)
	{
		for (TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& DebugComponent : *Tracks)
		{
			FilterTrack(DebugComponent, TrackFilterBox->GetText().ToString(), !ShouldDisplayEmptyTracks(), Settings.HiddenTrackTypes);
		}
	}

	// Both trees restore their own expansion state below.
	// Without this guard every node whose state the tree view had not seen yet would fire OnExpansionChanged
	// and re-walk the entire other tree, which is quadratic in the track count.
	TGuardValue<bool> ExpansionChangedGuard(bInExpansionChanged, true);
	TrackTreeView->Refresh();
	TimelinesView->Refresh();
}


TSharedRef<SWidget> SRewindDebugger::MakeFilterMenu()
{
	FMenuBuilder Builder(true, nullptr);
	Builder.AddWidget(TrackFilterBox.ToSharedRef(), FText(), true, false);

	Builder.BeginSection("TrackTypes", LOCTEXT("Track Types", "Track Types"));

	const TArrayView<RewindDebugger::FRewindDebuggerTrackType> TrackTypes = TrackTypesAttribute.Get();

	for (const RewindDebugger::FRewindDebuggerTrackType& TrackType : TrackTypes)
	{
		Builder.AddMenuEntry(
			TrackType.DisplayName,
			FText::Format(LOCTEXT("FilterTrackToolTip", "Show tracks of type {0}"), { TrackType.DisplayName }),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([this, TrackType]() { ToggleHideTrackType(TrackType.Name); }),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, TrackType]() { return !ShouldHideTrackType(TrackType.Name); })),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);
	}

	Builder.AddSeparator();

	Builder.AddMenuEntry(
		LOCTEXT("DisplayEmptyTracks", "Show Empty Object Tracks"),
		LOCTEXT("DisplayEmptyTracksToolTip", "Show Object/Component tracks which have no sub tracks with any debug data"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &SRewindDebugger::ToggleDisplayEmptyTracks),
			FCanExecuteAction(),
			FIsActionChecked::CreateRaw(this, &SRewindDebugger::ShouldDisplayEmptyTracks)),
		NAME_None,
		EUserInterfaceActionType::ToggleButton
	);

	Builder.AddSeparator();
	
	Builder.AddMenuEntry(
		LOCTEXT("Sort Objects By Name", "Sort Objects By Name"),
		LOCTEXT("Sort Objects By Name Tooltip", "Object Tracks will be sorted alphabetically"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &SRewindDebugger::SortObjectsByName),
			FCanExecuteAction(),
			FIsActionChecked::CreateRaw(this, &SRewindDebugger::ShouldSortObjectsByName)),
		NAME_None,
		EUserInterfaceActionType::ToggleButton
	);
		Builder.AddMenuEntry(
    		LOCTEXT("Sort Objects By Id", "Sort Objects By Time"),
    		LOCTEXT("Sort Objects By Id Tooltip", "Object Tracks will be sorted by Id, making older objects display first"),
    		FSlateIcon(),
    		FUIAction(
    			FExecuteAction::CreateRaw(this, &SRewindDebugger::SortObjectsByTime),
    			FCanExecuteAction(),
    			FIsActionChecked::CreateRaw(this, &SRewindDebugger::ShouldSortObjectsByTime)),
    		NAME_None,
    		EUserInterfaceActionType::ToggleButton
    	);

	return Builder.MakeWidget();
}

void SRewindDebugger::OnSelectedTrackChanged(TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedItem, ESelectInfo::Type SelectInfo)
{
	if (SelectedComponent)
	{
		SelectedComponent->SetIsSelected(false);
	}

	SelectedComponent = SelectedItem;

	if (SelectedComponent)
	{
		SelectedComponent->SetIsSelected(true);
	}

	OnTrackSelectionChanged.ExecuteIfBound(SelectedItem);
}

TSharedPtr<SWidget> SRewindDebugger::OnContextMenuOpening()
{
	return BuildTrackContextMenu.Execute();
}

FReply SRewindDebugger::OnSelectActorClicked()
{
	if (FRewindDebugger* RewindDebugger = FRewindDebugger::Instance())
	{
		RewindDebugger->BeginDebugTargetPicking(FRewindDebugger::FOnDebugTargetPicked::CreateSP(this, &SRewindDebugger::SetDebuggedObject));
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
