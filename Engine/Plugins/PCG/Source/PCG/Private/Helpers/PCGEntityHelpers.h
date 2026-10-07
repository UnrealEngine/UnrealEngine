// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"

class IPCGGraphExecutionSource;
struct FVerseTagTypeInfoContainer;

namespace verse
{
	class entity;
	class simulation_entity;
}

namespace PCGEntityHelpers
{
	verse::entity* GetEntity(const IPCGGraphExecutionSource* InExecutionSource);
	verse::simulation_entity* GetSimulationEntity(const IPCGGraphExecutionSource* InExecutionSource);
	TArray<TNonNullPtr<verse::entity>> FindEntitiesByTag(const IPCGGraphExecutionSource* InExecutionSource, const FVerseTagTypeInfoContainer& InTags);
}