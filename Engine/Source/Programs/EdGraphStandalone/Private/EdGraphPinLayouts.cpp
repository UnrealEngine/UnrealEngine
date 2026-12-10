// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EdGraphPinLayouts.h"

#include "K2NodeLayouts.h"
#include "LayoutArchive.h"
#include "Modules/ModuleManager.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EdGraphPinLayouts)

IMPLEMENT_MODULE(FDefaultModuleImpl, EdGraphStandalone);

namespace UE::EdGraphStandalone::Private
{
	// How the references a pin holds to other pins go through an archive: they stay
	// references, a node and a pin id, where Engine resolves them to pins.
	struct FPinLayoutLinks
	{
		static void SerializeReference(FArchive& Ar, FEdGraphPinReferenceLayout& Reference)
		{
			bool bNullPtr = Reference.OwningNode == nullptr;
			if (Ar.IsLoading() && PeekUInt32(Ar) > 1)
			{
				Ar.SetError();
				return;
			}
			if (!UE::EdGraphSerialization::SerializePinReference(Ar, bNullPtr, Reference.OwningNode, Reference.PinId))
			{
				if (Ar.IsLoading())
				{
					Reference = FEdGraphPinReferenceLayout();
				}
				return;
			}
			if (!Reference.OwningNode)
			{
				// A reference that is not null names a node.
				Ar.SetError();
			}
		}

		static void SerializeReferences(FArchive& Ar, TArray<FEdGraphPinReferenceLayout>& References)
		{
			int32 Num = References.Num();
			UE::EdGraphSerialization::SerializePinArrayNum(Ar, Num);
			if (Ar.IsLoading())
			{
				// A reference is at least the four bytes that say it is null.
				if (Ar.IsError() || Num < 0 || Num > (Ar.TotalSize() - Ar.Tell()) / 4)
				{
					Ar.SetError();
					return;
				}
				References.SetNum(Num);
			}
			for (FEdGraphPinReferenceLayout& Reference : References)
			{
				SerializeReference(Ar, Reference);
				if (Ar.IsError())
				{
					return;
				}
			}
		}

		static void SerializeLinkedTo(FArchive& Ar, FEdGraphPinLayout& Pin) { SerializeReferences(Ar, Pin.LinkedTo); }
		static void SerializeSubPins(FArchive& Ar, FEdGraphPinLayout& Pin) { SerializeReferences(Ar, Pin.SubPins); }
		static void SerializeParentPin(FArchive& Ar, FEdGraphPinLayout& Pin) { SerializeReference(Ar, Pin.ParentPin); }
		static void SerializeReferencePassThroughConnection(FArchive& Ar, FEdGraphPinLayout& Pin) { SerializeReference(Ar, Pin.ReferencePassThroughConnection); }
	};
}

bool FEdGraphNodeDataLayout::Serialize(FArchive& Ar)
{
	using namespace UE::EdGraphStandalone::Private;

	if (!FObjectDataLayout::Serialize(Ar))
	{
		return false;
	}
	UObject* Node = GetSerializedExport();

	// UEdGraphPin::SerializeAsOwningNode.
	int32 NumPins = Pins.Num();
	UE::EdGraphSerialization::SerializePinArrayNum(Ar, NumPins);
	if (Ar.IsLoading())
	{
		// Before a pin comes whether it is null, its node and its id: 24 bytes.
		if (Ar.IsError() || NumPins < 1 || NumPins > (Ar.TotalSize() - Ar.Tell()) / 24)
		{
			Ar.SetError();
			return false;
		}
		Pins.SetNum(NumPins);
	}
	else if (NumPins < 1)
	{
		// Bytes without a pin would not be read as a node's again.
		Ar.SetError();
		return false;
	}

	for (FEdGraphPinLayout& Pin : Pins)
	{
		bool bNullPtr = false;
		if (Ar.IsLoading() && PeekUInt32(Ar) != 0)
		{
			Ar.SetError();
			return false;
		}

		if (!Ar.IsLoading())
		{
			Pin.OwningNode = Node;
		}
		TObjectPtr<UObject> OwningNode = Node;
		FGuid PinGuid = Pin.PinId;
		const bool bHasPin = UE::EdGraphSerialization::SerializeOwnedPin(Ar, bNullPtr, OwningNode, PinGuid, [&Ar, &Pin, &OwningNode, Node]()
		{
			// Only what the reference says is a pin of this export is read as one.
			if (!Ar.IsError() && OwningNode == Node)
			{
				UE::EdGraphSerialization::FPinSerializer::Serialize(Ar, Pin, FPinLayoutLinks());
			}
		});
		if (!bHasPin || Ar.IsError() || OwningNode != Node || Pin.OwningNode != Node || Pin.PinId != PinGuid)
		{
			Ar.SetError();
			return false;
		}
	}
	return true;
}

TConstArrayView<UE::FNativeLayoutDeclaration> UE::EdGraphStandalone::GetExportDataLayouts()
{
	using UE::FNativeLayoutDeclaration;
	static const FNativeLayoutDeclaration Declarations[] =
	{
		FNativeLayoutDeclaration::EveryExport(FObjectDataLayout::StaticStruct()),

		// The exports inside a graph, which has its nodes in UEdGraph::Nodes.
		FNativeLayoutDeclaration::ExportsInside(FEdGraphNodeDataLayout::StaticStruct(), TEXT("Nodes")),
		FNativeLayoutDeclaration::ExportsInside(FK2NodeEditablePinBaseDataLayout::StaticStruct(), TEXT("Nodes")),
		FNativeLayoutDeclaration::ExportsInside(FK2NodeDynamicCastDataLayout::StaticStruct(), TEXT("Nodes")),
	};
	return Declarations;
}

void UE::EdGraphStandalone::AddRedirectsToEngineTypes()
{
	TArray<FCoreRedirect> Redirects;
	ForEachObjectWithPackage(FEdGraphNodeDataLayout::StaticStruct()->GetPackage(), [&Redirects](UObject* Object)
	{
		const ECoreRedirectFlags Type = Object->IsA<UScriptStruct>() ? ECoreRedirectFlags::Type_Struct : Object->IsA<UEnum>() ? ECoreRedirectFlags::Type_Enum : ECoreRedirectFlags::None;
		if (Type != ECoreRedirectFlags::None)
		{
			for (const TCHAR* Package : { TEXT("/Script/Engine."), TEXT("/Script/BlueprintGraph.") })
			{
				Redirects.Emplace(Type, Package + Object->GetName(), Object->GetPathName());
			}
		}
		return true;
	}, EGetObjectsFlags::None);
	FCoreRedirects::AddRedirectList(Redirects, TEXT("EdGraphStandalone"));
}
