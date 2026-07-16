// Copyright Epic Games, Inc. All Rights Reserved.

#include "FBX/EntityPrefabFbxExporter.h"

#include "EntityPrefab.h"
#include "Exporters/Exporter.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Templates/Casts.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "EntityPrefabMeshGather.h"
#include "FBX/EntityPrefabFbxWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabFbxExporter)

UEntityPrefabFbxExporter::UEntityPrefabFbxExporter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UEntityPrefab::StaticClass();
	bText = false;
	PreferredFormatIndex = 0;
	FormatExtension.Add(TEXT("FBX"));
	FormatDescription.Add(TEXT("FBX File"));
}

bool UEntityPrefabFbxExporter::SupportsObject(UObject* Object) const
{
	// Tight scoping: without this, Super::SupportsObject would accept any UBlueprint
	// (UEntityPrefab's base), causing this exporter to compete for every Blueprint.
	return Super::SupportsObject(Object) && Object != nullptr && Object->IsA<UEntityPrefab>();
}

bool UEntityPrefabFbxExporter::ExportBinary(UObject* Object, const TCHAR* /*Type*/, FArchive& /*Ar*/,
                                         FFeedbackContext* /*Warn*/, int32 /*FileIndex*/, uint32 /*PortFlags*/)
{
	using namespace UE::Interchange::Exporter;

	const UEntityPrefab* Prefab = CastChecked<UEntityPrefab>(Object);

	TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(
		NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage(), NAME_None, RF_Transient));
	GatherFromPrefab(Prefab, *Container);
	return ExportToFbx(Container.Get(), UExporter::CurrentFilename, GetBatchMode());
}
