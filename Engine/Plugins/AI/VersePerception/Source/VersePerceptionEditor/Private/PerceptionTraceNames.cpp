// Copyright Epic Games, Inc. All Rights Reserved.

#include "PerceptionTraceNames.h"

#include "IGameplayProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::VersePerception::Editor
{

const FName GameplayProviderName("GameplayProvider");

const IGameplayProvider* FindGameplayProvider(const TraceServices::IAnalysisSession* Session)
{
	return Session != nullptr ? Session->ReadProvider<IGameplayProvider>(GameplayProviderName) : nullptr;
}

FString GetTracedObjectName(const IGameplayProvider* GameplayProvider, uint64 ObjectId)
{
	const FObjectInfo* Info = GameplayProvider != nullptr ? GameplayProvider->FindObjectInfo(ObjectId) : nullptr;
	if (Info == nullptr || Info->Name == nullptr)
	{
		return FString::Printf(TEXT("0x%llx"), ObjectId);
	}

	const FObjectInfo* OuterInfo = GameplayProvider->FindObjectInfo(Info->GetOuterUObjectId());
	return OuterInfo != nullptr && OuterInfo->Name != nullptr ? FString::Printf(TEXT("%s (%s)"), Info->Name, OuterInfo->Name) : FString(Info->Name);
}

} // namespace UE::VersePerception::Editor
