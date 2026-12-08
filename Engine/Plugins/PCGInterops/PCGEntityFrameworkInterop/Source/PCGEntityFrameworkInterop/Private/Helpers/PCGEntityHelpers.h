// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "Templates/SubclassOf.h"

class IPCGGraphExecutionSource;
class UStaticMesh;
struct FVerseTagTypeInfoContainer;

namespace verse
{
	class entity;
	class mesh_component;
	class simulation_entity;
}

namespace PCGEntityHelpers
{
	verse::entity* GetEntity(const IPCGGraphExecutionSource* InExecutionSource);
	verse::simulation_entity* GetSimulationEntity(const IPCGGraphExecutionSource* InExecutionSource);
	TArray<TNonNullPtr<verse::entity>> FindEntitiesByTag(const IPCGGraphExecutionSource* InExecutionSource, const FVerseTagTypeInfoContainer& InTags);

	/** The Verse mesh_component class generated for InMesh, or null when the mesh has none (outside the editor, only loaded classes are considered). */
	TSubclassOf<verse::mesh_component> FindMeshComponentClassForMesh(const UStaticMesh* InMesh);
}