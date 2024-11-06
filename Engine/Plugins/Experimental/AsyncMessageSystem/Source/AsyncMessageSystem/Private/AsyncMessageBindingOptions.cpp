// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageBindingOptions.h"

FAsyncMessageBindingOptions::FAsyncMessageBindingOptions(const ETickingGroup DesiredTickGroup)
	: Type(EBindingType::UseTickGroup)
	, Group(DesiredTickGroup)
{ }

FAsyncMessageBindingOptions::FAsyncMessageBindingOptions(const ENamedThreads::Type NamedThread)
	: Type(EBindingType::UseTaskId)
	, TaskId(NamedThread)
{ }

FAsyncMessageBindingOptions::FAsyncMessageBindingOptions(const UE::Tasks::ETaskPriority InTaskPriority, const UE::Tasks::EExtendedTaskPriority InExtendedTaskPriority)
	: Type(EBindingType::UseTaskPriorities)
	, TaskPriority(InTaskPriority)
	, ExtendedTaskPriority(InExtendedTaskPriority)
{ }

bool FAsyncMessageBindingOptions::operator==(const FAsyncMessageBindingOptions& Other) const
{
	return
		Type == Other.Type &&
		Group == Other.Group &&
		TaskId == Other.TaskId &&
		TaskPriority == Other.TaskPriority && 
		ExtendedTaskPriority == Other.ExtendedTaskPriority;
}

bool FAsyncMessageBindingOptions::operator!=(const FAsyncMessageBindingOptions& Other) const
{
	return !(*this == Other);
}

uint32 GetTypeHash(const FAsyncMessageBindingOptions& Opts)
{
	uint32 Hash = 0;

	Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Opts.Type)));
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int32>(Opts.Group)));
	Hash = HashCombine(Hash, GetTypeHash(Opts.TaskId));
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int8>(Opts.TaskPriority)));
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int32>(Opts.ExtendedTaskPriority)));
	
	return Hash;
}
