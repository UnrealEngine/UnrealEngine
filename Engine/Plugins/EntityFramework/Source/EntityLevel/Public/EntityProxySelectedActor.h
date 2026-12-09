// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Delegates/Delegate.h"
#include "Entity.h"
#include "Misc/AssertionMacros.h"
#include "Component.h"
#include "Templates/NonNullPointer.h"

// This file should no longer be necessary, because forwarding selection from bridge actors is done via
//  the IForwardsSelectionToTypedElement interface.

class AEntityProxyActor;
namespace verse
{
	class component;
}

#if WITH_EDITOR
	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	DECLARE_DELEGATE_TwoParams(FSetSelectedCorrespondingActorCallback, TNonNullPtr<AActor>, TNonNullPtr<verse::entity>);

	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	void RegisterSetSelectedCorrespondingActorCallback(FName ComponentClassName, 
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const FSetSelectedCorrespondingActorCallback& Callback) 
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{ 
		ensure(false); 
	}

	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	void UnregisterSetSelectedCorrespondingActorCallback(FName ComponentClassName) { ensure(false); }

	template <UE::CDerivedFrom<verse::component> TComponentClass>
	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	void RegisterCorrespondingActorCallbackForComponentType(
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const FSetSelectedCorrespondingActorCallback& Callback) 
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{ 
		ensure(false); 
	}

	template <UE::CDerivedFrom<verse::component> TComponentClass>
	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	void RegisterDefaultCorrespondingActorCallbackForComponentType() { ensure(false); }

	template <UE::CDerivedFrom<verse::component> TComponentClass>
	UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
	void UnregisterSetSelectedCorrespondingActorCallback() { ensure(false); }

	namespace EntityActorProxyInternal
	{
		UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
		void RegisterDefaultSetSelectedCorrespondingActorCallbacks() { ensure(false); }
		UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
		void UnregisterSetSelectedCorrespondingActorCallbacks() { ensure(false); }
		UE_DEPRECATED(5.8, "Use IForwardsSelectionToTypedElement for forwarding selection from bridge actors")
		void ExecuteSelectedCorrespondingActorCallbacks(TNonNullPtr<AActor>, TNonNullPtr<verse::entity>) { ensure(false); }
	}	

#endif