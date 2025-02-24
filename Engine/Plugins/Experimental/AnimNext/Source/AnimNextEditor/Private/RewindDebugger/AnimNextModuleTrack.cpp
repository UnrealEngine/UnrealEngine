// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextModuleTrack.h"

#include "AnimNextProvider.h"
#include "Editor.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Serialization/ObjectReader.h"


#define LOCTEXT_NAMESPACE "AnimNextModuleTrack"

namespace UE::AnimNextEditor
{

static const FName AnimNextModulesName("AnimNextModules");

 FName FAnimNextModuleTrackCreator::GetTargetTypeNameInternal() const
 {
 	static const FName ObjectName("AnimNextComponent");
	return ObjectName;
}

	
FText FAnimNextModuleTrack::GetDisplayNameInternal() const
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(*IRewindDebugger::Instance()->GetAnalysisSession());
	const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider");
	const IGameplayProvider* GameplayProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<IGameplayProvider>("GameplayProvider");

 	if (InstanceId != 0)
 	{
 		if (const FDataInterfaceData* Data = AnimNextProvider->GetDataInterfaceData(InstanceId))
 		{
			const FObjectInfo& ModuleInfo = GameplayProvider->GetObjectInfo(Data->AssetId);
			return FText::FromString(ModuleInfo.Name);
		}
 	}
	
 	return NSLOCTEXT("RewindDebugger", "AnimNextModuleTrackName", "Module");
}

void FAnimNextModuleTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({AnimNextModulesName, LOCTEXT("AnimNextModule", "AnimNextModules")});
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FAnimNextModuleTrackCreator::CreateTrackInternal(uint64 ObjectId) const
{
	return MakeShared<FAnimNextModuleTrack>(ObjectId);
}

		
FAnimNextModuleTrack::FAnimNextModuleTrack(uint64 InObjectId) :
	ObjectId(InObjectId)
{
	Initialize();
}
	
FAnimNextModuleTrack::FAnimNextModuleTrack(uint64 InObjectId, uint64 InInstanceId) :
   	ObjectId(InObjectId),
	InstanceId(InInstanceId)
{
   	Initialize();
}
	
	
FAnimNextModuleTrack::~FAnimNextModuleTrack()
{
 	if (UPropertyBagDetailsObject* DetailsObject = DetailsObjectWeakPtr.Get())
   	{
   		DetailsObject->ClearFlags(RF_Standalone);
   	}
}
	
void FAnimNextModuleTrack::Initialize()
{
	ExistenceRange = MakeShared<SEventTimelineView::FTimelineEventData>();
	ExistenceRange->Windows.Add({0,0, GetDisplayNameInternal(), GetDisplayNameInternal(), FLinearColor(0.1f,0.15f,0.11f)});
	
   	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
   	FDetailsViewArgs DetailsViewArgs;
   	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
   	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	InitializeDetailsObject();
}
	
UPropertyBagDetailsObject* FAnimNextModuleTrack::InitializeDetailsObject()
{
	UPropertyBagDetailsObject* DetailsObject = NewObject<UPropertyBagDetailsObject>();
	DetailsObject->SetFlags(RF_Standalone);
	DetailsObjectWeakPtr = MakeWeakObjectPtr(DetailsObject);
	DetailsView->SetObject(DetailsObject);
 	return DetailsObject;
}


TSharedPtr<SWidget> FAnimNextModuleTrack::GetTimelineViewInternal()
{
	return SNew(SEventTimelineView)
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.EventData_Raw(this, &FAnimNextModuleTrack::GetExistenceRange);}

bool FAnimNextModuleTrack::UpdateInternal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNextModuleTrack::UpdateInternal);
 	
	IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
 	const TRange<double> ViewRange = RewindDebugger->GetCurrentViewRange();
	
	const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession();

 	bool bChanged = false;
	
	if (const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider"))
	{
		double CurrentScrubTime = IRewindDebugger::Instance()->CurrentTraceTime();

		UPropertyBagDetailsObject* DetailsObject = DetailsObjectWeakPtr.Get();
		if (DetailsObject == nullptr)
		{
			// this should not happen unless the object was garbage collected (which should not happen since it's marked as Standalone)
			Initialize();
		}

		if (InstanceId == 0)
		{
			AnimNextProvider->GetModuleId(ObjectId, InstanceId);
		}
		
		if (RewindDebugger->IsTraceFileLoaded()) // this currently crashes for object references on loaded trace files, so temporarily disabling it
		{
			DetailsObject->Properties.Reset();
		}

		if(InstanceId != 0)
		{
			
			if (const FDataInterfaceData* Data = AnimNextProvider->GetDataInterfaceData(InstanceId))
			{
				if (PreviousScrubTime != CurrentScrubTime)
				{
					PreviousScrubTime = CurrentScrubTime;
					
					if (!RewindDebugger->IsTraceFileLoaded()) // this currently crashes for object references on loaded trace files, so temporarily disabling it
					{
						const TraceServices::IFrameProvider& FramesProvider = TraceServices::ReadFrameProvider(*AnalysisSession);
						TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

						DetailsObject->Properties.Reset();

						TraceServices::FFrame MarkerFrame;
						if(FramesProvider.GetFrameFromTime(ETraceFrameType::TraceFrameType_Game, CurrentScrubTime, MarkerFrame))
						{
							Data->VariablesTimeline.EnumerateEvents(MarkerFrame.StartTime, MarkerFrame.EndTime, [DetailsObject](double InStartTime, double InEndTime, uint32 InDepth, const TArray<uint8>& VariableData)
							{
								FObjectReader Archive(VariableData);
								DetailsObject->Properties.Serialize(Archive);
							
								return TraceServices::EEventEnumerate::Stop;
							});
						}
					}
				}
		
				ExistenceRange->Windows.SetNum(1,EAllowShrinking::No);
				ExistenceRange->Windows[0].TimeStart = Data->StartTime;
				ExistenceRange->Windows[0].TimeEnd = Data->EndTime;
			}

			TArray<uint64, TInlineAllocator<32>> CurrentChildren;
		
			// update/create child tracks
			AnimNextProvider->EnumerateChildInstances(InstanceId, [this, &bChanged, &CurrentChildren, &ViewRange](const FDataInterfaceData& ChildData)
			{
				if (ChildData.StartTime < ViewRange.GetUpperBoundValue() && ChildData.EndTime > ViewRange.GetLowerBoundValue())
				{
					CurrentChildren.Add(ChildData.InstanceId);
					if (!Children.ContainsByPredicate([&ChildData](TSharedPtr<FAnimNextModuleTrack>& Child) { return Child->InstanceId == ChildData.InstanceId; } ))
					{
						Children.Add(MakeShared<FAnimNextModuleTrack>(ObjectId, ChildData.InstanceId));
						bChanged = true;
					}
				}
			});
			
			int32 NumRemoved = Children.RemoveAll([&CurrentChildren](TSharedPtr<FAnimNextModuleTrack>& Child)
			{
				return !CurrentChildren.Contains(Child->InstanceId);
			});
			bChanged |= (NumRemoved > 0);
		}

		for (auto& Child : Children)
		{
			bChanged |= Child->Update();
		}
	}
	
 	return bChanged;
}

void FAnimNextModuleTrack::IterateSubTracksInternal(TFunction<void(TSharedPtr<FRewindDebuggerTrack> SubTrack)> IteratorFunction)
{
	for(TSharedPtr<FAnimNextModuleTrack>& Track : Children)
	{
		IteratorFunction(Track);
	}
};

bool FAnimNextModuleTrack::HandleDoubleClickInternal()
{
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

		const IGameplayProvider* GameplayProvider = AnalysisSession->ReadProvider<IGameplayProvider>("GameplayProvider");
		const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider");

		if (InstanceId != 0)
		{
			if (const FDataInterfaceData* ModuleData = AnimNextProvider->GetDataInterfaceData(InstanceId))
			{
				const FObjectInfo& AssetInfo = GameplayProvider->GetObjectInfo(ModuleData->AssetId);
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(AssetInfo.PathName);
				return true;
			}
		}
	}
	return false;
}
	
	
bool FAnimNextModuleTrackCreator::HasDebugInfoInternal(uint64 ObjectId) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNextModuleTrack::HasDebugInfoInternal);

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
    
		const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider");
    
		uint64 ModuleId;
		return AnimNextProvider->GetModuleId(ObjectId, ModuleId);
	}

	return false;
}


}

#undef LOCTEXT_NAMESPACE