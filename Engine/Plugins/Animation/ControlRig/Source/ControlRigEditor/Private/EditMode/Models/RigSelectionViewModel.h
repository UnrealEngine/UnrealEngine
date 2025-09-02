// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRig.h"
#include "Delegates/Delegate.h"

namespace UE::ControlRigEditor
{

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnControlSelected, UControlRig* /*Subject*/, FRigControlElement* /*ControlElement*/, bool /*bSelected*/);
	
/**
 * Responsible for invoking an event when control rig selection changes.
 * The intention is for this to be a view model for UI.
 */
class FRigSelectionViewModel : public FNoncopyable
{
public:

	~FRigSelectionViewModel();

	/** Called when the global array of control rigs that the user is working on changes. */
	void RefreshSubscriptions(TConstArrayView<TWeakObjectPtr<UControlRig>> InControlRigs);
	
	/** Invoked when a control rig is selected. */
	FOnControlSelected& OnControlSelected() { return OnControlSelectedDelegate; }

private:

	/** The control rigs we subscribed to in the past. */
	TArray<TWeakObjectPtr<UControlRig>> SubscribedToRigs;

	/** Invoked when a control rig is selected. */
	FOnControlSelected OnControlSelectedDelegate;

	/** Unbinds all subscriptions. */
	void CleanupSubscriptions();

	void BroadcastOnRigElementSelected(UControlRig* InSubject, FRigControlElement* InElement, bool bIsSelected);
};
}

