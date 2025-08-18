// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonObjectStructInterface.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"

namespace JsonObjectStructInterface
{
	static UE::FMutex GStructConvertersMapMutex;
	static TMap<const UScriptStruct*, const IJsonObjectStructConverter*> GStructConvertersMap;
}

void FJsonObjectStructInterfaceRegistry::RegisterStructConverter(const UScriptStruct* ScriptStruct, const IJsonObjectStructConverter* ConverterInterface)
{
	UE::TUniqueLock Lock(JsonObjectStructInterface::GStructConvertersMapMutex);
	JsonObjectStructInterface::GStructConvertersMap.Add(ScriptStruct, ConverterInterface);
}

void FJsonObjectStructInterfaceRegistry::UnregisterStructConverter(const UScriptStruct* ScriptStruct)
{
	UE::TUniqueLock Lock(JsonObjectStructInterface::GStructConvertersMapMutex);
	JsonObjectStructInterface::GStructConvertersMap.Remove(ScriptStruct);
}

namespace UE::Json::Private
{
	const IJsonObjectStructConverter* GetStructConverterInterface(const UScriptStruct* ScriptStruct)
	{
		UE::TUniqueLock Lock(JsonObjectStructInterface::GStructConvertersMapMutex);
		return JsonObjectStructInterface::GStructConvertersMap.FindRef(ScriptStruct);
	}
}