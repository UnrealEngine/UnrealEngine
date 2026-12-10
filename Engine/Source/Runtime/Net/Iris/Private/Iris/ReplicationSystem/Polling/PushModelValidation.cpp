// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/Polling/PushModelValidation.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
#include "Iris/Core/IrisLog.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "UObject/UnrealType.h"
#endif

namespace UE::Net
{

bool FReplicationStatePushValidationContext::ShouldCaptureMemberValues(const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex) const
{
	return Collector.ShouldCaptureMemberValues(Descriptor, MemberIndex);
}

void FReplicationStatePushValidationContext::ReportUnmarkedMember(const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex, FString&& PrevValue, FString&& NewValue)
{
	bHasUnmarkedMembers = true;
	Collector.AddUnmarkedMember(ObjectIndex, Descriptor, MemberIndex, MoveTemp(PrevValue), MoveTemp(NewValue));
}

}

namespace UE::Net::Private
{

FPushModelValidationCollector::FPushModelValidationCollector(const FPushModelValidationReportedMembers& InReportedMembers)
: ReportedMembers(&InReportedMembers)
{
}

bool FPushModelValidationCollector::IsReported(const FPushModelValidationMemberKey& Key) const
{
	return ReportedMembers != nullptr && ReportedMembers->Contains(Key);
}

bool FPushModelValidationCollector::ShouldCaptureMemberValues(const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex) const
{
	const FPushModelValidationMemberKey Key{Descriptor->DescriptorIdentifier, MemberIndex};
	return !IsReported(Key) && !CollectedMembers.Contains(Key);
}

void FPushModelValidationCollector::AddUnmarkedMember(FInternalNetRefIndex ObjectIndex, const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex, FString&& PrevValue, FString&& NewValue)
{
	const FPushModelValidationMemberKey Key{Descriptor->DescriptorIdentifier, MemberIndex};
	if (IsReported(Key))
	{
		return;
	}

	bool bIsAlreadyCollected = false;
	CollectedMembers.Add(Key, &bIsAlreadyCollected);
	if (bIsAlreadyCollected)
	{
		return;
	}

	UnmarkedMembers.Add({.PrevValue = MoveTemp(PrevValue), .NewValue = MoveTemp(NewValue), .Descriptor = Descriptor, .ObjectIndex = ObjectIndex, .MemberIndex = MemberIndex});
}

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
void ReportUnmarkedPushBasedMembers(FReplicationSystemInternal& ReplicationSystemInternal, const FPushModelValidationCollector& Collector)
{
	check(!ReplicationSystemInternal.IsInParallelPhase());

	TConstArrayView<FPushModelValidationCollector::FUnmarkedMember> UnmarkedMembers = Collector.GetUnmarkedMembers();
	if (UnmarkedMembers.IsEmpty())
	{
		return;
	}

	IRIS_PROFILER_SCOPE(ReportUnmarkedPushBasedMembers);

	FPushModelValidationReportedMembers& ReportedMembers = ReplicationSystemInternal.GetPushModelValidationReportedMembers();
	const FNetRefHandleManager& NetRefHandleManager = ReplicationSystemInternal.GetNetRefHandleManager();
	for (const FPushModelValidationCollector::FUnmarkedMember& UnmarkedMember : UnmarkedMembers)
	{
		const FReplicationStateDescriptor* Descriptor = UnmarkedMember.Descriptor;

		bool bIsAlreadyReported = false;
		ReportedMembers.Add({Descriptor->DescriptorIdentifier, UnmarkedMember.MemberIndex}, &bIsAlreadyReported);
		if (bIsAlreadyReported)
		{
			continue;
		}

		const FProperty* Property = Descriptor->MemberProperties[UnmarkedMember.MemberIndex];
		TStringBuilder<256> PropertyName;
		PropertyName << Property->GetPathName();
		if (Property->ArrayDim > 1)
		{
			PropertyName.Appendf(TEXT("[%u]"), Descriptor->MemberPropertyDescriptors[UnmarkedMember.MemberIndex].ArrayIndex);
		}

		if (UnmarkedMember.PrevValue.IsEmpty() && UnmarkedMember.NewValue.IsEmpty())
		{
			UE_LOGF(LogIris, Warning, "Push model property changed value but was not marked dirty. Property: %ls Object: %ls", PropertyName.ToString(), *NetRefHandleManager.PrintObjectFromIndex(UnmarkedMember.ObjectIndex));
		}
		else
		{
			UE_LOGF(LogIris, Warning, "Push model property changed value but was not marked dirty. Property: %ls Object: %ls PrevValue: %ls NewValue: %ls", PropertyName.ToString(), *NetRefHandleManager.PrintObjectFromIndex(UnmarkedMember.ObjectIndex), *UnmarkedMember.PrevValue, *UnmarkedMember.NewValue);
		}

		ensureAlwaysMsgf(false, TEXT("Push Model Property changed value, but was not marked dirty! Property=%s"), PropertyName.ToString());
	}
}
#endif

}
