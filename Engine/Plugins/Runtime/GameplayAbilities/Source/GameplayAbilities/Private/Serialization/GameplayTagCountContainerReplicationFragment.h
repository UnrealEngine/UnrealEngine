// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "Iris/ReplicationState/PropertyReplicationState.h"
#include "Iris/ReplicationSystem/ReplicationFragment.h"
#include "Templates/UniquePtr.h"

namespace UE::Net
{

FReplicationFragment* CreateAndRegisterGameplayTagCountContainerReplicationFragment(UObject* Owner, const FReplicationStateDescriptor* Descriptor, FFragmentRegistrationContext& Context);

/**
 * ReplicationFragment for FGameplayTagCountContainer.
 *
 * The default property fragment applies received data by pushing the whole external state onto the object, which
 * copies the entire container over the live one. Only Owner is a UPROPERTY, so that copy discards every other
 * member - the tag count maps, the explicit tag container, and the registered tag-event delegates. UE-381939 is
 * the delegate case: counts arrive on the client but GameplayTagEventMap is left empty, so nothing fires.
 *
 * This fragment dequantizes straight into the live container instead, so counts are applied through the
 * container's own SetTagCount path and its delegates both survive and broadcast.
 */
class FGameplayTagCountContainerReplicationFragment : public FReplicationFragment
{
public:
	FGameplayTagCountContainerReplicationFragment(EReplicationFragmentTraits InTraits, UObject* InOwner, const FReplicationStateDescriptor* InDescriptor);

	void Register(FFragmentRegistrationContext& Context);

protected:
	virtual void ApplyReplicatedState(FReplicationStateApplyContext& Context) const override;
	virtual bool PollReplicatedState(FReplicationStatePollContext& Context) override;
	virtual void CallRepNotifies(FReplicationStateApplyContext& Context) override;
	virtual void CollectOwner(FReplicationStateOwnerCollector* Owners) const override;

private:
	void CallRepNotify(FReplicationStateApplyContext& Context);

private:
	TRefCountPtr<const FReplicationStateDescriptor> ReplicationStateDescriptor;
	TUniquePtr<FPropertyReplicationState> SrcReplicationState;
	UObject* Owner = nullptr;

	/**
	 * Tags applied from the previous payload, which is what makes a removal distinguishable from a local addition.
	 *
	 * Iris sends whole state rather than legacy's explicit removals list, so absence from a payload cannot mean
	 * "removed" on its own: a predicted or otherwise locally added tag is absent from every payload and would be
	 * clobbered. Only a tag this fragment previously applied and that the server has since dropped is a removal.
	 */
	mutable TArray<FGameplayTag> PreviouslyAppliedTags;
};

}
