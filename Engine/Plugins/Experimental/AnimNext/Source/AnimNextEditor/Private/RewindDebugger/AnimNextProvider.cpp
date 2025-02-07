// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextProvider.h"
#include "ObjectTrace.h"

FName FAnimNextProvider::ProviderName("AnimNextProvider");

#define LOCTEXT_NAMESPACE "AnimNextProvider"

FAnimNextProvider::FAnimNextProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

void FAnimNextProvider::AppendModule(uint64 InModuleInstanceId, uint64 InModuleAssetId, uint64 InOuterObjectId)
{
	Session.WriteAccessCheck();

	ComponentIdToModuleId.Add(InOuterObjectId, InModuleInstanceId);

	TSharedRef<FDataInterfaceData> Data = MakeShared<FDataInterfaceData>(Session);
	Data->InstanceId = InModuleInstanceId;
	Data->AssetId = InModuleAssetId;

	DataInterfaceData.Add( InModuleInstanceId, Data);
}

void FAnimNextProvider::AppendVariables(double ProfileTime, double RecordingTime, uint64 DataInterfaceId, const TArrayView<const uint8>& VariableData)
{

	Session.WriteAccessCheck();
	
	if (const TSharedRef<FDataInterfaceData>* Data = DataInterfaceData.Find(DataInterfaceId))
	{
		(*Data)->VariablesTimeline.AppendEvent(ProfileTime, TArray<uint8>(VariableData));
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

#undef LOCTEXT_NAMESPACE
