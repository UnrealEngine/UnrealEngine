// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::UAF::Editor
{	
	struct FDebugObjectIdentifier
	{
		TWeakObjectPtr<UObject> Object;
		uint64 TraceId = 0;
		FString Label;
		FString FullPath;
	};
		
	class IDebugObjectSelector
	{
	public:
		virtual ~IDebugObjectSelector() = default;
		
		using FOnDebugObjectChanged = TMulticastDelegate<void()>;

		virtual FDebugObjectIdentifier GetDebugObject() const = 0;

		// Selects the supplied debug object, or clears the selection if it is empty. Broadcasts the change.
		virtual void SetDebugObject(const FDebugObjectIdentifier& InDebugObject) = 0;

		virtual FDelegateHandle RegisterOnDebugObjectChanged(FOnDebugObjectChanged::FDelegate InDelegate) = 0;

		virtual bool UnregisterOnDebugObjectChanged(const FDelegateHandle InHandle) = 0;
	};
}