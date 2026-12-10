// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetaData/Record/EntityMetaDataComponentLevel.h"

class FPackageStructuredMetadataContext;

namespace verse
{
class component;
}

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Write
{

/**
 * Captures InComponent at its level, the level InSaveContext (the save writing the record) writes.
 *
 * Results:
 *   - the header: each subobject at every depth (subobject property path, class, SubObjectName);
 *   - the payload: the recorded values;
 *   - the operations of the override sets of the component and of its subobjects, onto both;
 *   - each header entry holds its subobject's SubObjectNameChain (FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain), from
 *     the subobject's real outers;
 *   - returns false when the component's class has no generated structs.
 *
 * How the operations are captured:
 *   - a property of the same type in the generated struct keeps its operation subtree;
 *   - a converted property (an object reference stored as a path) is Replace when overridden;
 *   - a component the override system does not track, or overrides whole, is Replace at both roots;
 *   - an array of subobjects' element list is Replace when the engine recorded an operation on the array: such an array is saved whole
 *     (an array without ExperimentalOverridableLogic, FArrayProperty::SerializeItem), so its list replaces the parent level's.
 *
 * When a subobject's header entry is Add:
 *   - this level set the reference to it (the field's operation is Replace or Add);
 *   - a subobject among its outers was set here;
 *   - this level only saved values in it or under it: then with bValuesOnly (the entry names the subobject those values are for);
 *   - for an array element: this level saved the array, or values in or under the element.
 *
 * Asset wrappers:
 *   - a Verse asset wrapper's asset path is captured as its AssetForEditor, the value its package saves, with the operation the override
 *     system recorded on it like any other property;
 *   - resolving gives a material saved with no path its class's MaterialPath, as loading does (RecordLoadingRules::ApplyMaterialPathFallback).
 *
 * Edge cases:
 *   - a natively serialized struct is only ever overridden whole, so a Modified one becomes Replace, as its value is written whole;
 *   - in a component saved whole, and under a subobject set at this level, the entry of a single field holding the subobject instancing gives
 *     that field is marked bValuesOnly (RecordLoadingRules::IsReferenceInstancedFromArchetype): the save does not write the reference to it;
 *   - subobjects the save leaves out (RecordLoadingRules::IsSaved) are captured as loading gives them: the archetype's subobject that
 *     instancing gives their field, of which the level holds nothing;
 *   - where the level saves that field (an operation on it, its owner set at this level, or its owner saved whole), a single field's
 *     subobject the save leaves out is not captured and the level is not representable (OutComponentLevel.bNotRepresentable): the record cannot name an
 *     object its package does not save.
 */
ENTITY_API bool CaptureComponentLevel(const FPackageStructuredMetadataContext& InSaveContext, const verse::component& InComponent, Record::FComponentLevel& OutComponentLevel);

} // namespace UE::EntityMetaData::Write

#endif // WITH_EDITORONLY_DATA
