// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextProvider.h"
#include "ObjectTrace.h"

FName FAnimNextProvider::ProviderName("AnimNextProvider");

#define LOCTEXT_NAMESPACE "AnimNextProvider"

FAnimNextProvider::FAnimNextProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

void FAnimNextProvider::AppendInstance(uint64 InstanceId, uint64 HostInstanceId, uint64 AssetId, uint64 OuterObjectId)
{
	Session.WriteAccessCheck();

	if (HostInstanceId == 0)
	{
		ComponentIdToModuleId.Add(OuterObjectId, InstanceId);
	}

	TSharedRef<FDataInterfaceData> Data = MakeShared<FDataInterfaceData>(Session);
	Data->InstanceId = InstanceId;
	Data->HostInstanceId = HostInstanceId;
	Data->OuterObjectId = OuterObjectId;
	Data->AssetId = AssetId;

	DataInterfaceData.Add(InstanceId, Data);
}

void FAnimNextProvider::AppendVariables(double ProfileTime, double RecordingTime, uint64 DataInterfaceId, const TArrayView<const uint8>& VariableData)
{
	Session.WriteAccessCheck();
	
	if (const TSharedRef<FDataInterfaceData>* Data = DataInterfaceData.Find(DataInterfaceId))
	{
		if (!VariableData.IsEmpty())
		{
			(*Data)->VariablesTimeline.AppendEvent(ProfileTime, TArray<uint8>(VariableData));
		}
		(*Data)->EndTime = RecordingTime;
		if ((*Data)->StartTime < 0)
		{
			(*Data)->StartTime = RecordingTime;
		}
	}
}

bool FAnimNextProvider::GetModuleId(uint64 ComponentId, uint64& OutModuleId) const
{
	Session.ReadAccessCheck();
	
	if (const uint64* Id = ComponentIdToModuleId.Find(ComponentId))
	{
		OutModuleId = *Id;
		return true;
	}
	return false;
}

const FDataInterfaceData* FAnimNextProvider::GetDataInterfaceData(uint64 DataInterfaceId) const
{
	const TSharedRef<FDataInterfaceData>* Data = DataInterfaceData.Find(DataInterfaceId);
	if (Data)
	{
		return &**Data;
	}
	return nullptr;
}

void FAnimNextProvider::EnumerateChildInstances(uint64 InstanceId, TFunctionRef<void(const FDataInterfaceData&)> Callback) const
{
	Session.ReadAccessCheck();

	for (auto& Data : DataInterfaceData)
	{
		const TSharedPtr<FDataInterfaceData>& Instance = Data.Value;
		
		if (Instance->HostInstanceId == InstanceId)
		{
			Callback(*Instance);
		}
	}
}

#undef LOCTEXT_NAMESPACE
