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

 	uint64 ModuleId;
 	if (AnimNextProvider->GetModuleId(ObjectId, ModuleId))
 	{
 		if (const FDataInterfaceData* Data = AnimNextProvider->GetDataInterfaceData(ModuleId))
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
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	InitializeDetailsObject();
}
	
	
FAnimNextModuleTrack::~FAnimNextModuleTrack()
{
 	if (UPropertyBagDetailsObject* DetailsObject = DetailsObjectWeakPtr.Get())
   	{
   		DetailsObject->ClearFlags(RF_Standalone);
   	}
}
	
UPropertyBagDetailsObject* FAnimNextModuleTrack::InitializeDetailsObject()
{
	UPropertyBagDetailsObject* DetailsObject = NewObject<UPropertyBagDetailsObject>();
	DetailsObject->SetFlags(RF_Standalone);
	DetailsObjectWeakPtr = MakeWeakObjectPtr(DetailsObject);
	DetailsView->SetObject(DetailsObject);
	return DetailsObject;
}


bool FAnimNextModuleTrack::UpdateInternal()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnimNextModuleTrack::UpdateInternal);
 	
	IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	
	const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession();
	
	if (const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider"))
	{
		double CurrentScrubTime = IRewindDebugger::Instance()->CurrentTraceTime();
		if (PreviousScrubTime != CurrentScrubTime)
		{
			PreviousScrubTime = CurrentScrubTime;

			UPropertyBagDetailsObject* DetailsObject = DetailsObjectWeakPtr.Get();
			if (DetailsObject == nullptr)
			{
				// this should not happen unless the object was garbage collected (which should not happen since it's marked as Standalone)
				DetailsObject = InitializeDetailsObject();
			}

			DetailsObject->Properties.Reset();

			if (!RewindDebugger->IsTraceFileLoaded()) // this currently crashes for object references on loaded trace files, so temporarily disabling it
			{
				const TraceServices::IFrameProvider& FramesProvider = TraceServices::ReadFrameProvider(*AnalysisSession);
				TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
			
				TraceServices::FFrame MarkerFrame;
				if(FramesProvider.GetFrameFromTime(ETraceFrameType::TraceFrameType_Game, CurrentScrubTime, MarkerFrame))
				{
					uint64 ModuleId;
					if (AnimNextProvider->GetModuleId(ObjectId, ModuleId))
					{
						if (const FDataInterfaceData* Data = AnimNextProvider->GetDataInterfaceData(ModuleId))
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
			}
		}
	}
	
 	return false;
}

void FAnimNextModuleTrack::IterateSubTracksInternal(TFunction<void(TSharedPtr<FRewindDebuggerTrack> SubTrack)> IteratorFunction)
{
};

bool FAnimNextModuleTrack::HandleDoubleClickInternal()
{
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

		const IGameplayProvider* GameplayProvider = AnalysisSession->ReadProvider<IGameplayProvider>("GameplayProvider");
		const FAnimNextProvider* AnimNextProvider = IRewindDebugger::Instance()->GetAnalysisSession()->ReadProvider<FAnimNextProvider>("AnimNextProvider");

		uint64 ModuleId;
		if (AnimNextProvider->GetModuleId(ObjectId, ModuleId))
		{
			if (const FDataInterfaceData* ModuleData = AnimNextProvider->GetDataInterfaceData(ModuleId))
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