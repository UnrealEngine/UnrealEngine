// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Readers of the entity metadata a transform_component writes on save (record rules: TransformEntityComponent.cpp): the local transform
// read from a composed record without loading the component, and the component's entry in the component reader registry. Editor only.

#include "MetaData/Read/TransformComponentMetaData.h"
#include "TransformEntityComponent.h"

#if WITH_EDITORONLY_DATA

#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"

namespace UE::EntityMetaData
{

/**
 * The "Transform" component reader, of FEntityMetaDataTransformComponentValues.
 *
 * Results:
 *   - FindComponent: the record's transform component (FindComponentOfKeyType of verse::transform_component);
 *   - Read: BuildTransformComponentValues (LocalTransform from the local transform property);
 *   - IsFieldUsed: the local transform field only (IsLocalTransformField).
 *
 * Who calls each member:
 *   - ReadComponentValues: GetValuesStruct, FindComponent, IsFieldUsed, Read;
 *   - the viewer's grid: GetValuesStruct, FindComponent, Read for the values of each level;
 *   - tools and dumps (the dev commands, the resolved tree dump, the tests' store descriptions): Name, and GetValuesStruct, FindComponent,
 *     Read;
 *   - RegisterComponentReader: Name, to replace the reader of that name (a module reloaded).
 *
 * Why no GetFieldSources: its read reports no stale source.
 *
 * Why no RefineStatus: it uses only the local transform field; the origin rule applies to the world transform, which folds the local transforms of
 * the entity and its ancestors (BuildWorldTransform).
 */
static Read::FComponentReader MakeTransformReader()
{
	Read::FComponentReader TransformReader;
	TransformReader.Name = FName(TEXT("Transform"));
	TransformReader.GetValuesStruct = &FEntityMetaDataTransformComponentValues::StaticStruct;
	TransformReader.FindComponent = [](const FEntityMetaDataComposedRecord& InRecord)
	{
		return InRecord.FindComponentOfKeyType<verse::transform_component>();
	};
	TransformReader.Read = [](const FEntityMetaDataComposedRecord& InRecord, void* OutValues, TArray<FName>* OutStaleSources)
	{
		return Read::BuildTransformComponentValues(InRecord, *static_cast<FEntityMetaDataTransformComponentValues*>(OutValues));
	};
	TransformReader.IsFieldUsed = [](const UClass&, FName InField)
	{
		return Read::IsLocalTransformField(InField);
	};
	return TransformReader;
}

/** The transform component's entry in the registry of component readers, at the module's static initialization. */
static const bool bComponentReaderRegistered = []()
{
	Read::RegisterComponentReader(MakeTransformReader());
	return true;
}();

bool Read::BuildTransformComponentValues(const FEntityMetaDataComposedRecord& InRecord, FEntityMetaDataTransformComponentValues& Out)
{
	const UClass& TransformClass = *verse::transform_component::StaticClass();
	const FEntityMetaDataComposedComponent* Component = InRecord.FindComponentOfKeyType<verse::transform_component>();
	if (Component == nullptr)
	{
		return false;
	}

	// The composed payload holds the complete value, every level applied over the class defaults.
	const FProperty* Field = nullptr;
	const void* Value = Component->FindPayloadValue(verse::transform_component::GetLocalTransformVerseName(), &Field);
	const FStructProperty* StructField = CastField<FStructProperty>(Field);
	if (Value == nullptr || StructField == nullptr || StructField->Struct != FVTransform::StaticStruct())
	{
		return false;
	}

	// Only whether an origin is set (at some level or by the class defaults) is recorded; when set, the local transform is relative to it
	const FProperty* Origin = Rules::FindPropertyByVerseName(TransformClass, verse::transform_component::GetOriginVerseName());
	Out.LocalTransform = VerseSpatialMath::GetFTransform(*static_cast<const FVTransform*>(Value));
	Out.bOriginSet = Origin == nullptr || Component->IsUnrecordedValueSet(TransformClass, Origin->GetFName());
	return true;
}

bool Read::IsLocalTransformField(FName InField)
{
	// Case-sensitive: a subclass field may differ from the local transform's name only by case (Rules::TVerseNameKeyFuncs)
	return Rules::GetVerseNameOfRecordKey(InField).IsEqual(verse::transform_component::GetLocalTransformVerseName(), ENameCase::CaseSensitive);
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
