// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/TaskGraphInterfaces.h"		// For ENamedThreads
#include "Engine/EngineBaseTypes.h"			// For ETickGround
#include "Tasks/TaskPrivate.h"				// For ETaskPriority/EExtendedTaskPriority

/**
 * Options used to specify when a binder would like to receive a message when it is broadcast.
 *
 * If you would like your listener to receive its messages within a specific tick group on the game thread,
 * then you can use binding options with the Type set to "UseTickGroup", and specify the tick group you want. 
 * 
 * If you would like your listener to receive its messages within a specific named thread and/or pool of named threads 
 * then you can specify the binding options with a Type of "UseTaskId", and specify the named thread on the TaskId.
 *
 * If you would like your listener to receive its messages from within a specifc set of UE::Tasks priority thread pools
 * then you can specify the binding options with a Type of "UseTaskPriorities", and then set the task priority and extended
 * priority. 
 */
struct ASYNCMESSAGESYSTEM_API FAsyncMessageBindingOptions final
{
	FAsyncMessageBindingOptions() = default;
	
	FAsyncMessageBindingOptions(const ETickingGroup DesiredTickGroup);
	
	FAsyncMessageBindingOptions(const ENamedThreads::Type NamedThread);
	
	FAsyncMessageBindingOptions(
		const UE::Tasks::ETaskPriority TaskPriority,
		const UE::Tasks::EExtendedTaskPriority ExtendedTaskPriority);	
	
	/**
	 * Determines which type of configuration this listener follows
	 */
	enum class EBindingType : uint8
	{
		/**
		 * If set, then this binding will receive a message on the main game thread during the specific tick group.
		 *
		 * The "Group" field will be used to identify which tick group to use.
		 */
		UseTickGroup = 0,

		/**
		 * If set, then this binding will receive a message on this TaskId's thread at some point
		 * The "TaskId" field will be used to determine which Named Thread to you would like to use.
		 */
		UseTaskId = 1,

		/**
		 * If set, then this binding will receive a message on a thread determined by the UE::Tasks::ETaskPriority
		 * and UE::Tasks::EExtendedTaskPriority.
		 * 
		 * The TaskPriority and ExtendedTaskPriority fields will be used to determine the UE::Tasks to launch
		 * which will process your bindings. 
		 */
		UseTaskPriorities = 2,
	};

	/**
	 * The type of binding options which should be used to determine where a listener would like
	 * to receive its messages. 
	 */
	EBindingType Type = EBindingType::UseTickGroup;

	/**
	 * Identifies the tick group which the binding object would like to receive a callback in
	 */
	ETickingGroup Group = ETickingGroup::TG_PostUpdateWork;
	
	/**
	 * Identifies the thread ID in which the binding object would like to receive a callback on
	 */
	int32 TaskId = ENamedThreads::Type::GameThread;

	/**
	 * Identifies the UE::Tasks task priority which this binding would like to receive a callback on
	 */
	UE::Tasks::ETaskPriority TaskPriority = UE::Tasks::ETaskPriority::Normal;

	/**
	* Identifies the UE::Tasks extended priority which this binding would like to receive a callback on
	*/
    UE::Tasks::EExtendedTaskPriority ExtendedTaskPriority = UE::Tasks::EExtendedTaskPriority::None;

	bool operator==(const FAsyncMessageBindingOptions& Other) const;
	bool operator!=(const FAsyncMessageBindingOptions& Other) const;
	ASYNCMESSAGESYSTEM_API friend uint32 GetTypeHash(const FAsyncMessageBindingOptions& Opts);
};