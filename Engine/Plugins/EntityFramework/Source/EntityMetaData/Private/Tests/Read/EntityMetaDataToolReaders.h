// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Reads of a resolved entity tree's nodes that only the tests and the dev tools make: the materials a tool shows for a node's mesh component,
 * and every metadata struct type a node resolves to. Built on the node's chain (Read::Private::MakeNodeChain) and the chain readers, as the
 * node readers are.
 */

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "MetaData/Read/EntityMetaDataReadResult.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "UObject/ObjectPtr.h"

class UMaterialInterface;
class UObject;
class UScriptStruct;

namespace UE::EntityMetaData::Tests
{

/**
 * The materials a dev tool shows for the node's mesh component: the values ReadComponentValues reads into FEntityMetaDataMeshComponentMaterials,
 * built with the component's mesh asset (GetMeshAssetPathFromRecord, loaded) by BuildMaterialInstances. OutMaterials is left empty when the
 * reader has no output or the mesh does not load. Unavailable when the node's chain cannot be made (MakeNodeChain), as a node reader. The
 * caller keeps the instances alive.
 */
Read::FReadResult BuildMeshMaterialsForTools(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, UObject* InMIDOuter, TArray<TObjectPtr<UMaterialInterface>>& OutMaterials);

/**
 * Every metadata struct type the node resolves to, written by itself or inherited. Works for a template-only node too, which has no record.
 * Nothing when the node's chain cannot be made (MakeNodeChain).
 *
 * Why not the types in the entity's own store: an instance that changed nothing about a metadata struct writes no entry for it. Listing
 * the store's pools would miss exactly the inherited ones.
 */
void GetComposedMetaDataStructs(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, TArray<const UScriptStruct*>& OutStructs);

} // namespace UE::EntityMetaData::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
