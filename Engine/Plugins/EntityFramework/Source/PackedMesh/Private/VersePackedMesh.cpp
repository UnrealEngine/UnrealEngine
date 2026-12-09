// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePackedMesh.h"

#include "Engine/AssetManager.h"
#include "PackedMesh.h"
#include "PackedMeshLog.h"
#include "Misc/CString.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "Serialization/Archive.h"
#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "Assets.packed_mesh.gen.ipp"

namespace verse
{
	PACKED_MESH_IMPL()

	packed_mesh::packed_mesh()
	{
		// Unlike mesh, there is no sensible default packed mesh; producers always set a path.
		InitializeDefaultAssetPath(FString());
	}

	UClass* packed_mesh::GetAssetStaticClass() const
	{
		return UPackedMesh::StaticClass();
	}

	void packed_mesh::SetInlinedPackedMesh(UPackedMesh* InPackedMesh)
	{
		InlinedPackedMesh = InPackedMesh;
		// SetAssetPath only runs when there's a path to drop, since it dirty-marks the path and runs PostSetAssetPath even
		// when the path is unchanged.
		if (!GetSoftObjectPath().IsNull())
		{
			SetAssetPath(FString());
		}
		// The cached object may be missing or stale (SetAssetPath only drops one the wrapper no longer resolves to, and doesn't
		// run without a path), and the inlined packed mesh is known, so cache it now.
		Object = InPackedMesh;
	}

	TSharedPtr<FStreamableHandle> packed_mesh::AsyncLoad(FStreamableDelegate DelegateToCall)
	{
		WarnIfArchetypeHoldsInlinedPackedMesh();
		if (InlinedPackedMesh == nullptr)
		{
			return Super::AsyncLoad(MoveTemp(DelegateToCall));
		}

		// The object is already in memory, so the request completes on the spot, and the caller still gets a handle and
		// its delegate on the streamable manager's usual schedule. The path is only the request key, never recorded.
		Object = InlinedPackedMesh;
		return UAssetManager::GetStreamableManager().RequestAsyncLoad(FSoftObjectPath(InlinedPackedMesh), MoveTemp(DelegateToCall));
	}

	void packed_mesh::WarnIfArchetypeHoldsInlinedPackedMesh()
	{
		if (bWarnedOfArchetypeInlinedPackedMesh || InlinedPackedMesh != nullptr)
		{
			return;
		}

		const packed_mesh* ArchetypeWrapper = Cast<packed_mesh>(GetArchetype());
		if (ArchetypeWrapper != nullptr && ArchetypeWrapper != this && ArchetypeWrapper->InlinedPackedMesh != nullptr)
		{
			bWarnedOfArchetypeInlinedPackedMesh = true;
			UE_LOGF(LogPackedMesh, Warning, "'%ls': its archetype holds an inlined packed mesh, which an instance created from an archetype does not carry; the wrapper has no packed mesh to load", *GetPathName());
		}
	}

	IMPLEMENT_FSTRUCTUREDARCHIVE_SERIALIZER(packed_mesh)

	void packed_mesh::Serialize(FArchive& Ar)
	{
		Super::Serialize(Ar);

		Ar << InlinedPackedMesh;

		if (Ar.IsLoading())
		{
			// The base synced the cached asset before InlinedPackedMesh was read, so it's synced again against the loaded state. A
			// loaded inlined packed mesh is known, so it's cached as SetInlinedPackedMesh caches it.
			SyncAssetPath(/*bReportToSnapshotConsumers*/ false);
			if (InlinedPackedMesh != nullptr)
			{
				Object = InlinedPackedMesh;
			}
		}
	}

	void packed_mesh::PostLoad()
	{
		Super::PostLoad();

		// An inlined packed mesh is resolved through InlinedPackedMesh alone, never through a soft path. Clear any path found
		// here so the wrapper always matches the state SetInlinedPackedMesh itself produces.
		if (InlinedPackedMesh != nullptr)
		{
			if (!GetSoftObjectPath().IsNull())
			{
				SetAssetPath(FString());
			}
		}
	}

	void packed_mesh::ExportCustomProperties(FOutputDevice& Out, uint32 Indent)
	{
		Super::ExportCustomProperties(Out, Indent);

		// A paste recreates the owning entity around both the wrapper and its packed mesh, so the reference travels relative to
		// the closest outer they share, and the import resolves it inside the pasted copy rather than in the source.
		if (InlinedPackedMesh == nullptr)
		{
			return;
		}
		int32 OuterDepth = 1;
		UObject* CommonOuter = GetOuter();
		while (CommonOuter != nullptr && !CommonOuter->IsA<UPackage>() && !InlinedPackedMesh->IsIn(CommonOuter))
		{
			CommonOuter = CommonOuter->GetOuter();
			++OuterDepth;
		}
		// Sharing nothing below the package means the packed mesh is not inlined in anything a copy of the entity carries.
		if (CommonOuter != nullptr && !CommonOuter->IsA<UPackage>())
		{
			Out.Logf(TEXT("%sCustomProperties InlinedPackedMesh OuterDepth=%d Path=%s\r\n"), FCString::Spc(Indent), OuterDepth, *InlinedPackedMesh->GetPathName(CommonOuter));
		}
	}

	void packed_mesh::ImportCustomProperties(const TCHAR* SourceText, FFeedbackContext* Warn)
	{
		Super::ImportCustomProperties(SourceText, Warn);

		if (!FParse::Command(&SourceText, TEXT("InlinedPackedMesh")))
		{
			return;
		}

		// Every object of a pasted entity is created before any property is imported, so the pasted packed mesh already
		// exists even when its own block comes later in the text.
		UPackedMesh* PackedMesh = nullptr;
		int32 OuterDepth = 0;
		FString RelativePath;
		if (FParse::Value(SourceText, TEXT("OuterDepth="), OuterDepth) && FParse::Value(SourceText, TEXT("Path="), RelativePath) && OuterDepth > 0)
		{
			UObject* CommonOuter = this;
			for (int32 Depth = 0; Depth < OuterDepth && CommonOuter != nullptr; ++Depth)
			{
				CommonOuter = CommonOuter->GetOuter();
			}
			if (CommonOuter != nullptr && !CommonOuter->IsA<UPackage>())
			{
				PackedMesh = FindObject<UPackedMesh>(CommonOuter, *RelativePath);
			}
		}

		// Whatever else the pasted text could resolve (a path carried in AssetForEditor) names another entity's packed mesh,
		// usually the source's; resolving nothing is safer than drawing it and saving a reference to it.
		UE_CLOGF(PackedMesh == nullptr, LogPackedMesh, Warning, "'%ls': the inlined packed mesh was not found in the pasted entity, so the packed mesh reference is cleared", *GetPathName());
		SetInlinedPackedMesh(PackedMesh);
	}

	void packed_mesh::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		packed_mesh* This = static_cast<packed_mesh*>(InThis);
		Collector.AddReferencedObject(This->InlinedPackedMesh, This);
	}

	UObject* packed_mesh::Load()
	{
		if (InlinedPackedMesh != nullptr)
		{
			Object = InlinedPackedMesh;
			return Object;
		}

		WarnIfArchetypeHoldsInlinedPackedMesh();
		return Super::Load();
	}

	bool packed_mesh::ResolvesTo(const UObject* InObject) const
	{
		return InlinedPackedMesh != nullptr ? InObject == InlinedPackedMesh && AssetForEditor.IsNull() : Super::ResolvesTo(InObject);
	}
}
