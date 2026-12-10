// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "EdGraph/Serialization/EdGraphPinData.h"
#include "JsonObjectGraph/NativeLayout.h"
#include "ObjectDataLayout.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "EdGraphPinLayouts.generated.h"

// The pins of a graph node as its export stores them, read with the code Engine reads them
// with (EdGraph/Serialization/EdGraphPinData.h) into the data UEdGraphPin has. The pins a
// pin refers to stay the references the export stores.

/** A reference to a pin of another node, or of the same one: null when OwningNode is. */
USTRUCT()
struct FEdGraphPinReferenceLayout
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> OwningNode;

	UPROPERTY()
	FGuid PinId;
};

/** A pin: its data, and what UEdGraphPin adds to it. */
USTRUCT()
struct FEdGraphPinLayout : public FEdGraphPinData
{
	GENERATED_BODY()

	// The export the pin is read from. Not reflected, so not printed.
	TObjectPtr<UObject> OwningNode;

	UPROPERTY()
	TArray<FEdGraphPinReferenceLayout> LinkedTo;

	UPROPERTY()
	TArray<FEdGraphPinReferenceLayout> SubPins;

	UPROPERTY()
	FEdGraphPinReferenceLayout ParentPin;

	UPROPERTY()
	FEdGraphPinReferenceLayout ReferencePassThroughConnection;

	// Engine can be configured to ignore that a pin is orphaned; here a pin is what its export says.
	static bool AreOrphanPinsEnabled() { return true; }
};

/**
 * What the export of a graph node holds after its tagged properties: what an object does
 * (FObjectDataLayout), and after it the pins UEdGraphNode::Serialize writes. A layout for
 * what a node class writes after them derives from this one (K2NodeLayouts.h).
 *
 * The bytes are read as pins only when there is at least one and every pin names the export
 * itself as its owner.
 */
USTRUCT()
struct FEdGraphNodeDataLayout : public FObjectDataLayout
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FEdGraphPinLayout> Pins;

	EDGRAPHSTANDALONE_API bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FEdGraphNodeDataLayout> : public TStructOpsTypeTraitsBase2<FEdGraphNodeDataLayout>
{
	enum
	{
		WithSerializer = true,
	};
};

namespace UE::EdGraphStandalone
{
	/** The layouts of this module and the exports each reads. */
	EDGRAPHSTANDALONE_API TConstArrayView<UE::FNativeLayoutDeclaration> GetExportDataLayouts();

	/**
	 * Redirects every struct and enum of this module from /Script/Engine and
	 * /Script/BlueprintGraph, where a package names them. To be called once the types of the
	 * program are registered.
	 */
	EDGRAPHSTANDALONE_API void AddRedirectsToEngineTypes();
}
