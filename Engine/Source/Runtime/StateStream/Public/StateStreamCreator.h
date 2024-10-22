// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"

#define UE_API STATESTREAM_API

class FSceneInterface;
class FStateStreamManagerImpl;

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FStateStreamRegisterContext
{
	FStateStreamManagerImpl& Manager;
	FSceneInterface* Scene;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

struct FStateStreamUnregisterContext
{
	FStateStreamManagerImpl& Manager;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FStateStreamCreator
{
public:
	using FRegisterFunction = TFunction<void(const FStateStreamRegisterContext&)>;
	using FUnregisterFunction = TFunction<void(const FStateStreamUnregisterContext&)>;
	UE_API FStateStreamCreator(uint32 Id, FRegisterFunction&& InRegisterFunction, FUnregisterFunction&& InUnregisterFunction);
	UE_API ~FStateStreamCreator();

	UE_API static void RegisterStateStreams(const FStateStreamRegisterContext&);
	UE_API static void UnregisterStateStreams(const FStateStreamUnregisterContext&);

private:
	FStateStreamCreator(const FStateStreamCreator&) = delete;
	FStateStreamCreator& operator=(const FStateStreamCreator&) = delete;

	FRegisterFunction RegisterFunction;
	FUnregisterFunction UnregisterFunction;

	static FStateStreamCreator* First;
	FStateStreamCreator* Next;
	FStateStreamCreator* Prev;
	uint32 Id;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

#undef UE_API
