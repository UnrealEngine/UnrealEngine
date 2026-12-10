// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Iris/IrisConfigInternal.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Templates/TypeHash.h"

namespace UE::Net
{
	typedef uint32 FInternalNetRefIndex;
}

namespace UE::Net::Private
{
	class FReplicationSystemInternal;
}

namespace UE::Net::Private
{

/** Identifies a replication state member. Uses the descriptor identifier rather than the descriptor since descriptor memory can be reused. */
struct FPushModelValidationMemberKey
{
	FReplicationStateIdentifier DescriptorIdentifier;
	uint32 MemberIndex = 0;

	bool operator==(const FPushModelValidationMemberKey& Other) const
	{
		return DescriptorIdentifier == Other.DescriptorIdentifier && MemberIndex == Other.MemberIndex;
	}
};

inline uint32 GetTypeHash(const FPushModelValidationMemberKey& Key)
{
	return HashCombineFast(GetTypeHash(Key.DescriptorIdentifier), ::GetTypeHash(Key.MemberIndex));
}

typedef TSet<FPushModelValidationMemberKey> FPushModelValidationReportedMembers;

/** Collects push based members that were modified without being marked dirty. Each poll task needs its own collector. */
class FPushModelValidationCollector
{
public:
	struct FUnmarkedMember
	{
		FString PrevValue;
		FString NewValue;
		const FReplicationStateDescriptor* Descriptor = nullptr;
		FInternalNetRefIndex ObjectIndex = 0;
		uint32 MemberIndex = 0;
	};

	FPushModelValidationCollector() = default;

	/** ReportedMembers must not be modified while the collector is in use. */
	explicit FPushModelValidationCollector(const FPushModelValidationReportedMembers& InReportedMembers);

	bool ShouldCaptureMemberValues(const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex) const;

	void AddUnmarkedMember(FInternalNetRefIndex ObjectIndex, const FReplicationStateDescriptor* Descriptor, uint32 MemberIndex, FString&& PrevValue, FString&& NewValue);

	TConstArrayView<FUnmarkedMember> GetUnmarkedMembers() const { return UnmarkedMembers; }

private:
	bool IsReported(const FPushModelValidationMemberKey& Key) const;

	const FPushModelValidationReportedMembers* ReportedMembers = nullptr;
	TSet<FPushModelValidationMemberKey> CollectedMembers;
	TArray<FUnmarkedMember> UnmarkedMembers;
};

#if UE_NET_IRIS_VALIDATE_PUSH_MODEL
/** Logs a warning and raises an ensure for collected members not yet reported by the replication system. Must not be called during a parallel phase. */
void ReportUnmarkedPushBasedMembers(FReplicationSystemInternal& ReplicationSystemInternal, const FPushModelValidationCollector& Collector);
#endif

}
