// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimNodeMessages.h"

struct FAnimNode_PoseSearchHistoryCollector_Base;

namespace UE::PoseSearch
{

struct IPoseHistory;

class POSESEARCH_API FPoseHistoryProvider : public UE::Anim::IGraphMessage
{
	DECLARE_ANIMGRAPH_MESSAGE(FPoseHistoryProvider);

public:
	FPoseHistoryProvider(const FAnimNode_PoseSearchHistoryCollector_Base* InHistoryCollector) : HistoryCollector(InHistoryCollector) { check(HistoryCollector); }
	const IPoseHistory& GetPoseHistory() const;
	
	UE_DEPRECATED(5.6, "Use GetPoseHistory instead")
	const FAnimNode_PoseSearchHistoryCollector_Base* GetHistoryCollector() const { return HistoryCollector; }

private:
	const FAnimNode_PoseSearchHistoryCollector_Base* HistoryCollector = nullptr;
};

} // namespace UE::PoseSearch