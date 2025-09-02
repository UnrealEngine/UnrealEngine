// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigSelectionViewModel.h"

#include "ControlRig.h"

namespace UE::ControlRigEditor
{
FRigSelectionViewModel::~FRigSelectionViewModel()
{
	CleanupSubscriptions();
}

void FRigSelectionViewModel::RefreshSubscriptions(TConstArrayView<TWeakObjectPtr<UControlRig>> InControlRigs)
{
	CleanupSubscriptions();

	for (const TWeakObjectPtr<UControlRig>& WeakControlRig : InControlRigs)
	{
		if (UControlRig* ControlRig = WeakControlRig.Get())
		{
			SubscribedToRigs.AddUnique(ControlRig);
			ControlRig->ControlSelected().AddRaw(this, &FRigSelectionViewModel::BroadcastOnRigElementSelected);
		}
	}
}

void FRigSelectionViewModel::CleanupSubscriptions()
{
	for (const TWeakObjectPtr<UControlRig>& WeakControlRig : SubscribedToRigs)
	{
		if (UControlRig* ControlRig = WeakControlRig.Get())
		{
			ControlRig->ControlSelected().RemoveAll(this);
		}
	}
		
	SubscribedToRigs.Reset();
}

void FRigSelectionViewModel::BroadcastOnRigElementSelected(
	UControlRig* InSubject, FRigControlElement* InElement, bool bIsSelected
	)
{
	OnControlSelectedDelegate.Broadcast(InSubject, InElement, bIsSelected);
}
}
