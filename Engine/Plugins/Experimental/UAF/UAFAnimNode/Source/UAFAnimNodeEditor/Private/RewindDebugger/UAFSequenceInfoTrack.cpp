// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFSequenceInfoTrack.h"

#include "UAFAnimNodeProvider.h"
#include "Common/ProviderLock.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Animation/AnimSequence.h"
#include "AnimNode/RigUnit_RunAnimNode_v2.h"
#include "Component/AnimNextComponent.h"
#include "TraceServices/Model/Frames.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "Hash/CityHash.h"
#include "Math/RandomStream.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/SCanvas.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSequenceInfoTrack)

#define LOCTEXT_NAMESPACE "UAFSequenceInfoTrack"

namespace UE::UAF::Editor
{
FName FUAFSequenceInfoTrackCreator::GetTargetTypeNameInternal() const
{
	return FRigUnit_RunAnimNode_v2::StaticStruct()->GetFName();
}


FText FUAFSequenceInfoTrack::GetDisplayNameInternal() const
{
	return NSLOCTEXT("RewindDebugger", "UAFSequenceInfoTrackName", "SequenceInfo");
}

void FUAFSequenceInfoTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ FUAFSequenceInfoTrack::TrackName, LOCTEXT("UAFSequenceInfo", "SequenceInfo")});
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FUAFSequenceInfoTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FUAFSequenceInfoTrack>(InObjectId.GetMainId());
}


void FUAFSequenceTraceInfoCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, class FDetailWidgetRow& HeaderRow,
                                                              IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
}

// Copied from SAnimNotifyPanel
// Todo: find common place for this to live
static FLinearColor GenerateColorFromName(FName Name)
{
	constexpr uint8 Saturation = 255;
	constexpr uint8 Luminosity = 255;
	const uint8 Hue = static_cast<uint8>(GetTypeHash(Name.ToString())) * 157;
	return FLinearColor::MakeFromHSV8(Hue, Saturation, Luminosity);
}

// Helper for lambdas
static const FUAFSequenceTraceInfo* ExtractSequenceTraceInfo(TSharedRef<IPropertyHandle> StructPropertyHandle)
{
	void* StructData = nullptr;
	FPropertyAccess::Result Result = StructPropertyHandle->GetValueData(StructData);
	if (Result != FPropertyAccess::Success)
		return nullptr;

	const FUAFSequenceTraceInfo* SequenceInfo = static_cast<FUAFSequenceTraceInfo*>(StructData);
	return SequenceInfo;
}

// Resolves a traced object id (as recorded by ObjectTrace) back to the live UObject, loading its
// package if necessary. Mirrors ResolveTracedObject in UAFAnimStructDebugProperties.cpp.
const UObject* FUAFSequenceInfoTrack::ResolveTracedObject(const IGameplayProvider& GameplayProvider, uint64 TracedObjectId)
{
	if (TracedObjectId == 0)
	{
		return nullptr;
	}

	const FObjectInfo& AssetInfo = GameplayProvider.GetObjectInfo(TracedObjectId);
	if (AssetInfo.GetUObjectId() != 0)
	{
		const FString PackagePathString = FPackageName::ObjectPathToPackageName(FString(AssetInfo.PathName));
		if (UPackage* Package = LoadPackage(nullptr, ToCStr(PackagePathString), LOAD_NoRedirects))
		{
			Package->FullyLoad();
			const FString AssetName = FPaths::GetBaseFilename(AssetInfo.PathName);
			return FindObject<UObject>(Package, *AssetName);
		}
	}

	// fallback for unsaved assets
	return FindObject<UObject>(nullptr, AssetInfo.PathName);
}

// Fills a single sequence-info row from a resolved sequence + its current playback time, deriving
// the play length and authored sync markers from the sequence asset.
static void PopulateSequenceTraceInfo(FUAFSequenceTraceInfo& OutTraceInfo, const UAnimSequence* AnimSequence, float CurrentTime)
{
	OutTraceInfo.AnimSequence = AnimSequence;
	OutTraceInfo.CurrentTimeSeconds = CurrentTime;

	if (AnimSequence)
	{
		OutTraceInfo.DurationSeconds = AnimSequence->GetPlayLength();

		OutTraceInfo.SyncMarkers.Reset(AnimSequence->AuthoredSyncMarkers.Num());
		for (auto Marker : AnimSequence->AuthoredSyncMarkers)
		{
			OutTraceInfo.SyncMarkers.Emplace(Marker.Time, Marker.MarkerName);
		}
	}
}

void FUAFSequenceTraceInfoCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle,
                                                                class IDetailChildrenBuilder& StructBuilder,
                                                                IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (FStructProperty* StructProperty = CastField<FStructProperty>(StructPropertyHandle->GetProperty()))
	{
		if (StructProperty->Struct == FUAFSequenceTraceInfo::StaticStruct())
		{
			static const FColor TimelineBackground(0xFF575761);
			static const FColor TimelineForeground(0xFFF59F00);
			constexpr float TimelineWidth = 300.f;
			constexpr float TimelineHeight = 20.f;

			const FUAFSequenceTraceInfo* SequenceInfo = ExtractSequenceTraceInfo(StructPropertyHandle);
			if (SequenceInfo == nullptr)
				return;

			FString SequenceName = SequenceInfo->AnimSequence.IsValid() ? SequenceInfo->AnimSequence->GetName() : TEXT("NULL");

			TSharedRef<SCanvas> TimelineCanvas =
				SNew(SCanvas)

				// Before playhead block
				+ SCanvas::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.Position(FVector2D::ZeroVector)
				.Size_Lambda( [=]()
				{
					const FUAFSequenceTraceInfo* UpdatedSequenceInfo = ExtractSequenceTraceInfo(StructPropertyHandle);
					if (UpdatedSequenceInfo == nullptr)
						return FVector2D::ZeroVector;
					return FVector2D(TimelineWidth * UpdatedSequenceInfo->CalcAnimTimeRatio(), TimelineHeight);
				} )
				[
					SNew(SColorBlock)
					.Color(TimelineForeground)
				]

				// After playhead block
				+ SCanvas::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.Position_Lambda([=]()
				{
					const FUAFSequenceTraceInfo* UpdatedSequenceInfo = ExtractSequenceTraceInfo(StructPropertyHandle);
					if (UpdatedSequenceInfo == nullptr)
						return FVector2D::ZeroVector;
					
					return FVector2D(UpdatedSequenceInfo->CalcAnimTimeRatio() * TimelineWidth, 0.f);
				})
				.Size_Lambda([=]()
				{
					const FUAFSequenceTraceInfo* UpdatedSequenceInfo = ExtractSequenceTraceInfo(StructPropertyHandle);
					if (UpdatedSequenceInfo == nullptr)
						return FVector2D::ZeroVector;
					
					return FVector2D(TimelineWidth * (1.0f - UpdatedSequenceInfo->CalcAnimTimeRatio()), TimelineHeight);
				})
				[
					SNew(SColorBlock)
					.Color(TimelineBackground)
				]

				// Time info
				+ SCanvas::Slot()
				.Position(FVector2D(TimelineWidth, 0.f))
				.Size(FVector2D(TimelineWidth, TimelineHeight))
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					                .Text_Lambda([=]()
					                {
					                	const FUAFSequenceTraceInfo* UpdatedSequenceInfo = ExtractSequenceTraceInfo(StructPropertyHandle);
					                	if (UpdatedSequenceInfo == nullptr)
					                		return FText::FromString("NULL");
						                return FText::FromString(
					   FString::Printf(TEXT("%.2fs (%.0f%%)"), UpdatedSequenceInfo->CurrentTimeSeconds, UpdatedSequenceInfo->CalcAnimTimeRatio() * 100.0f));
					                })
					                .Margin(FMargin(2.0f))
					                .Justification(ETextJustify::Left)
				];

			// Todo: how to do this with lambda?
			// Add all sync markers
			if (SequenceInfo->DurationSeconds > 0.0f)
			{
				for (auto Marker : SequenceInfo->SyncMarkers)
				{
					constexpr float MarkerHeight = 8.f;
					constexpr float MarkerWidth = 4.0f;
					float MarkerTimeRatio = Marker.Time / SequenceInfo->DurationSeconds;

					TimelineCanvas->AddSlot()
					              .HAlign(HAlign_Left)
					              .VAlign(VAlign_Center)
					              .Position(FVector2D((MarkerTimeRatio * TimelineWidth) - 0.5f * MarkerWidth,
					                                  (0.5f * (TimelineHeight) + MarkerHeight)))
					              .Size(FVector2D(MarkerWidth, MarkerHeight))
					[
						SNew(SColorBlock)
						.Color(GenerateColorFromName(Marker.Name))
						.ToolTipText(FText::FromString(Marker.Name.ToString()))
					];
				}
			}

			TSharedPtr<IPropertyHandle> SequenceProperty =
				StructPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFSequenceTraceInfo, AnimSequence));

			StructBuilder.AddCustomRow(LOCTEXT("FUAFSequenceTraceInfoRow", "FUAFSequenceTraceInfo"))
			             .NameContent()
				[
					SequenceProperty->CreatePropertyValueWidget()
				]
				.ValueContent()
				[
					TimelineCanvas
				];
		}
	}

	StructPropertyHandle->SetOnPropertyValueChanged(
		FSimpleDelegate::CreateLambda([]
		{
			UE_LOGF(LogTemp, Display, "PropertyChange");
		}));
}

static FLinearColor MakeSequenceCurveColor(uint32 InSeed, bool bInLine = false)
{
	FRandomStream Stream(InSeed);
	const uint8 Hue = static_cast<uint8>(Stream.FRand() * 255.0f);
	const uint8 SatVal = bInLine ? 196 : 128;
	return FLinearColor::MakeFromHSV8(Hue, SatVal, SatVal);
}

FUAFSequenceCurveTrack::FUAFSequenceCurveTrack(uint64 InObjectId, uint64 InSequenceId)
	: ObjectId(InObjectId)
	, SequenceId(InSequenceId)
{
	SetIsExpanded(false);
}

TSharedPtr<SCurveTimelineView::FTimelineCurveData> FUAFSequenceCurveTrack::GetCurveData() const
{
	if (!CurveData.IsValid())
	{
		CurveData = MakeShared<SCurveTimelineView::FTimelineCurveData>();
	}

	CurvesUpdateRequested++;

	return CurveData;
}

bool FUAFSequenceCurveTrack::UpdateInternal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUAFSequenceCurveTrack::UpdateInternal);

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TRange<double>& TraceTimeRange = RewindDebugger->GetCurrentTraceRange();
	const double StartTime = TraceTimeRange.GetLowerBoundValue();
	const double EndTime = TraceTimeRange.GetUpperBoundValue();

	const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession();
	if (AnalysisSession == nullptr)
	{
		return false;
	}
	
	const FUAFAnimNodeProvider* UAFAnimNodeProvider = AnalysisSession->ReadProvider<FUAFAnimNodeProvider>("UAFAnimNodeProvider");
	const IGameplayProvider* GameplayProvider = AnalysisSession->ReadProvider<IGameplayProvider>("GameplayProvider");

	bool bChanged = false;

	// Rebuild the weight curve periodically (matches FBlendWeightTrack's throttle). Every event for this
	// sequence is added, so a sequence playing on more than one node yields overlapping points.
	if (CurvesUpdateRequested > 10 && UAFAnimNodeProvider)
	{
		TArray<SCurveTimelineView::FTimelineCurveData::CurvePoint>& CurvePoints = GetCurveData()->Points;
		CurvePoints.SetNum(0, EAllowShrinking::No);

		TraceServices::FProviderReadScopeLock UAFProviderReadScope(*UAFAnimNodeProvider);
		if (const FSequenceInfoTimelineData* SequenceInfoData = UAFAnimNodeProvider->GetSequenceInfoTimelineData(ObjectId))
		{
			SequenceInfoData->NodeUpdateTimeline.EnumerateEvents(StartTime, EndTime,
				[&CurvePoints, this](double InStartTime, double InEndTime, uint32 InDepth, const FSequenceInfoData& Event)
				{
					if (Event.Sequence == SequenceId)
					{
						CurvePoints.Add({ Event.RecordingTime, Event.Weight });
					}
					return TraceServices::EEventEnumerate::Continue;
				});
		}

		CurvesUpdateRequested = 0;
	}

	// Resolve the display name and icon once from the traced sequence asset's object info.
	if (CurveName.IsEmpty() && GameplayProvider)
	{
		TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);
		if (const FObjectInfo* ObjectInfo = GameplayProvider->FindObjectInfo(SequenceId))
		{
			CurveName = FText::FromString(ObjectInfo->Name);
			if (const UStruct* FoundType = GameplayProvider->FindType(ObjectInfo->ClassId, true))
			{
				Icon = FSlateIconFinder::FindIconForClass(FoundType);
			}
			bChanged = true;
		}
	}

	return bChanged;
}

TSharedPtr<SWidget> FUAFSequenceCurveTrack::GetTimelineViewInternal()
{
	FLinearColor FillColor = MakeSequenceCurveColor(CityHash32(reinterpret_cast<const char*>(&SequenceId), sizeof(SequenceId)));
	FillColor.A = 0.5f;

	FLinearColor CurveColor = FillColor;
	CurveColor.R *= 0.5f;
	CurveColor.G *= 0.5f;
	CurveColor.B *= 0.5f;
	const FLinearColor SelectedColor = CurveColor;

	TSharedPtr<SCurveTimelineView> CurveTimelineView = SNew(SCurveTimelineView)
		.TrackName(GetDisplayNameInternal())
		.FillColor(FillColor)
		.CurveColor_Lambda([CurveColor, SelectedColor, this]() { return GetIsSelected() ? SelectedColor : CurveColor; })
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.RenderFill(true)
		.CurveData_Raw(this, &FUAFSequenceCurveTrack::GetCurveData);

	CurveTimelineView->SetFixedRange(0, 1);

	return CurveTimelineView;
}

bool FUAFSequenceCurveTrack::HandleDoubleClickInternal()
{
	const TraceServices::IAnalysisSession* AnalysisSession = IRewindDebugger::Instance()->GetAnalysisSession();
	const IGameplayProvider* GameplayProvider = AnalysisSession ? AnalysisSession->ReadProvider<IGameplayProvider>("GameplayProvider") : nullptr;
	if (GameplayProvider == nullptr)
	{
		return false;
	}

	const UObject* Sequence = nullptr;
	{
		TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);
		Sequence = FUAFSequenceInfoTrack::ResolveTracedObject(*GameplayProvider, SequenceId);
	}

	if (Sequence)
	{
		if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			return AssetEditorSubsystem->OpenEditorForAsset(const_cast<UObject*>(Sequence));
		}
	}

	return false;
}

FUAFSequenceInfoTrack::FUAFSequenceInfoTrack(uint64 InObjectId)
	: ObjectId(InObjectId)
{
	Initialize();
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FUAFSequenceInfoTrack::GetChildrenInternal(TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const
{
	return MakeConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>(reinterpret_cast<const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>*>(Children.GetData()), Children.Num());
}

FUAFSequenceInfoTrack::~FUAFSequenceInfoTrack()
{
}

void FUAFSequenceInfoTrack::Initialize()
{
	ExistenceRange = MakeShared<SEventTimelineView::FTimelineEventData>();
	ExistenceRange->EventWindows.Add({0, 0, GetDisplayNameInternal(), GetDisplayNameInternal(), FLinearColor(0.1f, 0.15f, 0.11f)});

	DetailsObject = TStrongObjectPtr(NewObject<UUAFSequenceInfoDetailsObject>());
}

TSharedPtr<SWidget> FUAFSequenceInfoTrack::GetDetailsViewInternal()
{
	TSharedPtr<IDetailsView> DetailsViewPtr = DetailsView.Pin();
	if (DetailsViewPtr)
	{
		return DetailsViewPtr;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewPtr = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView = DetailsViewPtr;

	DetailsViewPtr->SetObject(DetailsObject.Get());

	return DetailsViewPtr;
}

bool FUAFSequenceInfoTrack::UpdateInternal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUAFSequenceInfoTrack::UpdateInternal);

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession();

	bool bChanged = false;

	if (const FUAFAnimNodeProvider* UAFAnimNodeProvider = AnalysisSession->ReadProvider<FUAFAnimNodeProvider>("UAFAnimNodeProvider"))
	{
		if (ObjectId)
		{
			// Sync one child curve track per unique sequence active in the visible window. This runs
			// every frame (not just on scrub) so panning the view range adds/removes tracks correctly.
			TArray<uint64> UniqueSequenceIds;
			const TRange<double>& TraceTimeRange = RewindDebugger->GetCurrentTraceRange();
			const double TraceStartTime = TraceTimeRange.GetLowerBoundValue();
			const double TraceEndTime = TraceTimeRange.GetUpperBoundValue();

			{
				TraceServices::FProviderReadScopeLock UAFProviderReadScope(*UAFAnimNodeProvider);
				if (const FSequenceInfoTimelineData* SequenceInfoData = UAFAnimNodeProvider->GetSequenceInfoTimelineData(ObjectId))
				{
					SequenceInfoData->NodeUpdateTimeline.EnumerateEvents(TraceStartTime, TraceEndTime,
						[&UniqueSequenceIds, TraceStartTime, TraceEndTime](double InStartTime, double InEndTime, uint32 InDepth, const FSequenceInfoData& Event)
						{
							if (Event.Sequence != 0 && InEndTime > TraceStartTime && InStartTime < TraceEndTime)
							{
								UniqueSequenceIds.AddUnique(Event.Sequence);
							}
							return TraceServices::EEventEnumerate::Continue;
						});
				}
			}

			UniqueSequenceIds.Sort();

			if (Children.Num() != UniqueSequenceIds.Num())
			{
				bChanged = true;
			}

			Children.SetNum(UniqueSequenceIds.Num());
			for (int32 Index = 0; Index < UniqueSequenceIds.Num(); ++Index)
			{
				if (!Children[Index].IsValid() || Children[Index]->GetSequenceId() != UniqueSequenceIds[Index])
				{
					Children[Index] = MakeShared<FUAFSequenceCurveTrack>(ObjectId, UniqueSequenceIds[Index]);
					bChanged = true;
				}

				if (Children[Index]->Update())
				{
					bChanged = true;
				}
			}
		}

		// The Details View weak ptr is only valid while this track is selected and the panel is shown,
		// so skip the (relatively expensive) details rebuild entirely when it isn't visible.
		TSharedPtr<IDetailsView> DetailsViewPtr = DetailsView.Pin();
		const double CurrentScrubTime = RewindDebugger->CurrentTraceTime();
		if (ObjectId
			&& DetailsViewPtr
			&& PreviousScrubTime != CurrentScrubTime)
		{
			PreviousScrubTime = CurrentScrubTime;

			bool bFrameFound;
			TraceServices::FFrame MarkerFrame;
			{
				TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
				const TraceServices::IFrameProvider& FrameProvider = TraceServices::ReadFrameProvider(*AnalysisSession);
				bFrameFound = FrameProvider.GetFrameFromTime(TraceFrameType_Game, CurrentScrubTime, MarkerFrame);
			}

			if (bFrameFound)
			{
				TraceServices::FProviderReadScopeLock UAFProviderReadScope(*UAFAnimNodeProvider);
				if (const FSequenceInfoTimelineData* SequenceInfoData = UAFAnimNodeProvider->GetSequenceInfoTimelineData(ObjectId))
				{
					if (const IGameplayProvider* GameplayProvider = AnalysisSession->ReadProvider<IGameplayProvider>("GameplayProvider"))
					{
						TraceServices::FProviderReadScopeLock GameplayProviderReadScope(*GameplayProvider);

						TArray<FUAFSequenceTraceInfo>& OutSequenceInfo = DetailsObject->SequenceTraceInfo;
						OutSequenceInfo.Reset();

						// Each sequence-playing node emits one sequence-info event per frame (see UAF_TRACE_SEQUENCEINFO).
						// Collect this frame's events into one row per node, resolving the traced sequence id to the asset.
						TMap<uint64, int32> NodeIdToRowIndex;
						SequenceInfoData->NodeUpdateTimeline.EnumerateEvents(MarkerFrame.StartTime, MarkerFrame.EndTime,
							[&OutSequenceInfo, &NodeIdToRowIndex, GameplayProvider](double InStartTime, double InEndTime, uint32 InDepth, const FSequenceInfoData& Event)
							{
								int32 RowIndex;
								if (const int32* ExistingIndex = NodeIdToRowIndex.Find(Event.NodeId))
								{
									RowIndex = *ExistingIndex;
								}
								else
								{
									RowIndex = OutSequenceInfo.AddDefaulted();
									NodeIdToRowIndex.Add(Event.NodeId, RowIndex);
								}

								const UAnimSequence* AnimSequence = Cast<UAnimSequence>(FUAFSequenceInfoTrack::ResolveTracedObject(*GameplayProvider, Event.Sequence));
								PopulateSequenceTraceInfo(OutSequenceInfo[RowIndex], AnimSequence, Event.CurrentTime);

								return TraceServices::EEventEnumerate::Continue;
							});

						// Force a refresh so the sync markers rebuild. todo: how to handle without recreating UI?
						DetailsViewPtr->RequestForceRefresh();
					}
				}
			}
		}
	}

	return bChanged;
}

bool FUAFSequenceInfoTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession())
	{
		if (const FUAFAnimNodeProvider* UAFAnimNodeProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FUAFAnimNodeProvider>("UAFAnimNodeProvider"))
		{
			TraceServices::FProviderReadScopeLock ProviderReadScope(*UAFAnimNodeProvider);

			if (const FSequenceInfoTimelineData* Data = UAFAnimNodeProvider->GetSequenceInfoTimelineData(InObjectId.GetMainId()))
			{
				return Data->NodeUpdateTimeline.GetEventCount() != 0;
			}
		}
	}

	// We don't have any AnimOps
	return false;
}
}

#undef LOCTEXT_NAMESPACE
