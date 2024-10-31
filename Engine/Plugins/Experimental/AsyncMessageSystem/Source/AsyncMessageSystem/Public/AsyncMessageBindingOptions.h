// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineBaseTypes.h"			// For ETickGround
#include "Async/TaskGraphInterfaces.h"		// for ENamedThreads

/**
 * Options used to specify when a binder would like to receive a message when it is broadcast.
 */
struct ASYNCMESSAGESYSTEM_API FAsyncMessageBindingOptions final
{
	FAsyncMessageBindingOptions() = default;
	
	/**
	 * Determines which type of configuration this listener follows
	 */
	enum class EBindingType : uint8
	{
		/**
		 * If set, then this binding will receive a message on the main game thread during the specific tick group.
		 */
		UseTickGroup = 0,

		/**
		 * If set, then this binding will receive a message on this TaskId's thread at some point
		 */
		UseTaskId = 1,

		// TODO: UE::Tasks priority and extended priority groups
	};

	EBindingType Type = EBindingType::UseTickGroup;

	/**
	 * Identifies the tick group which the binding object would like to receive a callback in
	 */
	ETickingGroup Group = ETickingGroup::TG_PostUpdateWork;
		
	/**
	 * Identifies the thread ID in which the binding object would like to receive a callback on
	 */
	int32 TaskId = ENamedThreads::Type::GameThread;

	bool operator==(const FAsyncMessageBindingOptions& Other) const;
	bool operator!=(const FAsyncMessageBindingOptions& Other) const;
	ASYNCMESSAGESYSTEM_API friend uint32 GetTypeHash(const FAsyncMessageBindingOptions& Opts);
};