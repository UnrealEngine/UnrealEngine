// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessSharingText.h"

#include "Model/AIAwarenessTimeline.h"

namespace UE::AIAwarenessInsights::SharingTextPrivate
{
	/**
	 * Groups shares into fan-outs: shares with the same nonzero fan-out id and target, in order of their first share.
	 * Other shares (e.g. a receiver relaying in turn) can be recorded between them. A share without an id stands alone.
	 */
	struct FFanOutCollector
	{
		TArray<FAIAwarenessShareFanOut> FanOuts;
		TMap<TPair<uint32, uint64>, int32> IndexByKey;

		void Add(const FAIAwarenessShareRecord& Share)
		{
			const int32* ExistingIndex = Share.FanOutId != 0 ? IndexByKey.Find({ Share.FanOutId, Share.TargetId }) : nullptr;
			FAIAwarenessShareFanOut& FanOut = ExistingIndex ? FanOuts[*ExistingIndex] : FanOuts.AddDefaulted_GetRef();
			if (!ExistingIndex)
			{
				FanOut.First = &Share;
				if (Share.FanOutId != 0)
				{
					IndexByKey.Add({ Share.FanOutId, Share.TargetId }, FanOuts.Num() - 1);
				}
			}
			(Share.bAccepted ? FanOut.AcceptedBy : FanOut.RejectedBy).Add(Share.ReceiverId);
		}
	};

	/** Appends ". Accepted by: ..." and, when anyone rejected, ". Rejected by: ...". */
	void AppendFanOutReceivers(FString& Text, const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareFanOut& FanOut)
	{
		Text += FString::Printf(TEXT(". Accepted by: %s"), FanOut.AcceptedBy.IsEmpty() ? TEXT("nobody") : *SharingText::JoinAgentNames(Timeline, FanOut.AcceptedBy));
		if (!FanOut.RejectedBy.IsEmpty())
		{
			Text += FString::Printf(TEXT(". Rejected by: %s"), *SharingText::JoinAgentNames(Timeline, FanOut.RejectedBy));
		}
	}

	/** The members that had reported the relayed target to the group by the time of the share. */
	FString DescribeRelayReporters(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share)
	{
		TArray<uint64> Reporters = Timeline.GetGroupReporters(Share.GroupId, Share.TargetId, Share.Time);
		// A report with the group itself as reporter came from outside its members, e.g. a script.
		const bool bScripted = Reporters.Remove(Share.GroupId) > 0;
		if (Reporters.IsEmpty())
		{
			return bScripted ? FString(TEXT("a script")) : FString(TEXT("nobody recorded: before the trace, or a script"));
		}
		const FString Members = SharingText::JoinAgentNames(Timeline, Reporters);
		return bScripted ? Members + TEXT(", and a script") : Members;
	}
}

FString UE::AIAwarenessInsights::SharingText::JoinAgentNames(const FAIAwarenessTimeline& Timeline, TConstArrayView<uint64> AgentIds)
{
	return FString::JoinBy(AgentIds, TEXT(", "), [&Timeline](uint64 AgentId) { return Timeline.GetAgentDisplayName(AgentId); });
}

TArray<FAIAwarenessShareFanOut> UE::AIAwarenessInsights::SharingText::CollectFanOuts(const FAIAwarenessTimeline& Timeline, uint64 SenderId, TFunctionRef<bool(const FAIAwarenessShareRecord&)> IsShown)
{
	SharingTextPrivate::FFanOutCollector Collector;
	Timeline.EnumerateAgentSharesSent(SenderId, [&Collector, &IsShown](const FAIAwarenessShareRecord& Share)
	{
		if (IsShown(Share))
		{
			Collector.Add(Share);
		}
	});
	return MoveTemp(Collector.FanOuts);
}

TArray<FAIAwarenessShareFanOut> UE::AIAwarenessInsights::SharingText::CollectGroupFanOuts(const FAIAwarenessTimeline& Timeline, uint64 GroupId, TFunctionRef<bool(const FAIAwarenessShareRecord&)> IsShown)
{
	SharingTextPrivate::FFanOutCollector Collector;
	Timeline.EnumerateGroupShares(GroupId, [&Collector, &IsShown](const FAIAwarenessShareRecord& Share)
	{
		if (IsShown(Share))
		{
			Collector.Add(Share);
		}
	});
	return MoveTemp(Collector.FanOuts);
}

FString UE::AIAwarenessInsights::SharingText::DescribeGroupFanOut(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareFanOut& FanOut)
{
	const FAIAwarenessShareRecord& Share = *FanOut.First;
	const FString Target = Timeline.GetAgentDisplayName(Share.TargetId);
	const FString Mechanism = Timeline.GetName(NameDomains::ShareMechanism, Share.Mechanism);
	FString Text;
	if (Share.SenderId == Share.GroupId)
	{
		Text = FString::Printf(TEXT("Relayed %s (reported by %s) [%s]"), *Target, *SharingTextPrivate::DescribeRelayReporters(Timeline, Share), *Mechanism);
	}
	else
	{
		Text = FString::Printf(TEXT("%s shared %s through this %s [%s]"), *Timeline.GetAgentDisplayName(Share.SenderId), *Target,
			*Timeline.GetGroupTypeName(Share.GroupId).ToLower(), *Mechanism);
	}
	SharingTextPrivate::AppendFanOutReceivers(Text, Timeline, FanOut);
	return Text;
}

FString UE::AIAwarenessInsights::SharingText::DescribeFanOut(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareFanOut& FanOut)
{
	const FAIAwarenessShareRecord& Share = *FanOut.First;
	const bool bThroughGroup = Share.GroupId != 0 && Share.GroupId != Share.SenderId;
	FString Text = FString::Printf(TEXT("Shared awareness of %s%s [%s]"), *Timeline.GetAgentDisplayName(Share.TargetId),
		bThroughGroup ? *(TEXT(" via ") + GetGroupLabel(Timeline, Share.GroupId)) : TEXT(""),
		*Timeline.GetName(NameDomains::ShareMechanism, Share.Mechanism));
	SharingTextPrivate::AppendFanOutReceivers(Text, Timeline, FanOut);
	return Text;
}

FString UE::AIAwarenessInsights::SharingText::GetGroupLabel(const FAIAwarenessTimeline& Timeline, uint64 GroupId)
{
	return FString::Printf(TEXT("%s %s"), *Timeline.GetGroupTypeName(GroupId), *Timeline.GetAgentDisplayName(GroupId));
}

FString UE::AIAwarenessInsights::SharingText::DescribeShareSource(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share)
{
	FString Source;
	if (Share.GroupId != 0 && Share.SenderId == Share.GroupId)
	{
		Source = FString::Printf(TEXT("%s (reported by %s)"), *GetGroupLabel(Timeline, Share.GroupId), *SharingTextPrivate::DescribeRelayReporters(Timeline, Share));
	}
	else if (Share.GroupId != 0)
	{
		Source = FString::Printf(TEXT("%s via %s"), *Timeline.GetAgentDisplayName(Share.SenderId), *GetGroupLabel(Timeline, Share.GroupId));
	}
	else if (Share.SenderId != 0)
	{
		Source = Timeline.GetAgentDisplayName(Share.SenderId);
	}
	else
	{
		Source = TEXT("an unknown sender");
	}
	return FString::Printf(TEXT("%s [%s]"), *Source, *Timeline.GetName(NameDomains::ShareMechanism, Share.Mechanism));
}

FString UE::AIAwarenessInsights::SharingText::DescribeShareResult(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share)
{
	const FString ResultName = Timeline.GetName(NameDomains::ShareResult, Share.Result);
	if (!Share.bAccepted)
	{
		return FString::Printf(TEXT("rejected: %s"), *ResultName);
	}
	return ResultName.ToLower();
}

FString UE::AIAwarenessInsights::SharingText::DescribeGroupThreat(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change, EGroupThreatPerspective Perspective)
{
	const FString Target = Timeline.GetAgentDisplayName(Change.TargetId);
	if (Perspective == EGroupThreatPerspective::Group)
	{
		const FString Reporter = Timeline.GetAgentDisplayName(Change.ReporterId);
		switch (Change.Change)
		{
		case EAIAwarenessGroupThreatChangeKind::ReportedSeeing:
			return FString::Printf(TEXT("%s reported %s: seeing"), *Reporter, *Target);
		case EAIAwarenessGroupThreatChangeKind::ReportedLKP:
			return FString::Printf(TEXT("%s reported %s: last known position"), *Reporter, *Target);
		case EAIAwarenessGroupThreatChangeKind::ReporterLeft:
			return FString::Printf(TEXT("%s stopped reporting %s"), *Reporter, *Target);
		default:
			return FString::Printf(TEXT("Forgot %s"), *Target);
		}
	}

	const FString Group = GetGroupLabel(Timeline, Change.GroupId);
	switch (Change.Change)
	{
	case EAIAwarenessGroupThreatChangeKind::ReportedSeeing:
		return FString::Printf(TEXT("Reported %s to %s: seeing"), *Target, *Group);
	case EAIAwarenessGroupThreatChangeKind::ReportedLKP:
		return FString::Printf(TEXT("Reported %s to %s: last known position"), *Target, *Group);
	case EAIAwarenessGroupThreatChangeKind::ReporterLeft:
		return FString::Printf(TEXT("Stopped reporting %s to %s"), *Target, *Group);
	default:
		return FString::Printf(TEXT("%s forgot %s"), *Group, *Target);
	}
}
