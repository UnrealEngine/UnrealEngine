// Copyright Epic Games, Inc. All Rights Reserved.

#include "StaticMeshDescriptionCache.h"

#if WITH_EDITOR

#include "DerivedDataCache.h"
#include "DerivedDataCacheKeyBuilder.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Engine/StaticMeshSourceData.h"
#include "HAL/IConsoleManager.h"
#include "Math/BoxSphereBounds.h"
#include "MeshDescription.h"
#include "Serialization/CompactBinaryWriter.h"

static TAutoConsoleVariable<bool> CVarPutStaticMeshDescriptionInDDC(
	TEXT("r.StaticMesh.PutMeshDescriptionInDDC"),
	true,
	TEXT("Store committed static mesh source mesh descriptions as content-addressed records in the derived data cache."),
	ECVF_Default);

namespace UE::StaticMesh
{

DerivedData::FCacheKey MakeMeshDescriptionCacheKey(const FMeshDescriptionCacheId& CacheId)
{
	// Bump to orphan all existing records when the record layout changes.
	static const FGuid SchemaVersion(TEXT("8B5A3E62-4C09-4D2A-9F1E-6D7B20C415A8"));

	DerivedData::FCacheKeyBuilder KeyBuilder;
	KeyBuilder << SchemaVersion;
	KeyBuilder << CacheId.Hash;

	static const DerivedData::FCacheBucket Bucket(ANSITEXTVIEW("StaticMeshDescription"));
	return KeyBuilder.Build(Bucket);
}

const DerivedData::FValueId& GetMeshDescriptionValueId()
{
	static const DerivedData::FValueId Id = DerivedData::FValueId::FromName(ANSITEXTVIEW("MeshDescription"));
	return Id;
}

const DerivedData::FValueId& GetMeshDescriptionMetaValueId()
{
	static const DerivedData::FValueId Id = DerivedData::FValueId::FromName(ANSITEXTVIEW("Meta"));
	return Id;
}

void PutMeshDescriptionCacheRecord(
	DerivedData::IRequestOwner& Owner,
	const FSharedString& Name,
	const FStaticMeshSourceModel& SourceModel)
{
	using namespace UE::DerivedData;

	if (!CVarPutStaticMeshDescriptionInDDC.GetValueOnAnyThread())
	{
		return;
	}

	const FMeshDescriptionBulkData* BulkData = SourceModel.GetMeshDescriptionBulkData();
	if (BulkData == nullptr || BulkData->IsEmpty())
	{
		// Generated LODs have no committed mesh description and therefore no record.
		return;
	}

	const FMeshDescriptionCacheId CacheId = BulkData->GetUnversionedCacheId();
	if (!CacheId.IsValid())
	{
		return;
	}
	const FCacheKey CacheKey = MakeMeshDescriptionCacheKey(CacheId);

	// Assemble the record up front on the calling thread: the probe completion callback below
	// must not touch the source model (it runs on a cache thread with no asset lifetime
	// guarantees). At both call sites the payload is resident or local — just committed, or
	// just loaded by the build — so this costs no network I/O.
	FMeshDescriptionCachePayload CachePayload;
	if (!BulkData->TryGetCachePayload(CachePayload))
	{
		return;
	}

	FCbWriter MetaWriter;
	MetaWriter.BeginObject();
	MetaWriter.AddInteger(ANSITEXTVIEW("Schema"), 1);
	MetaWriter.AddInteger(ANSITEXTVIEW("FileVersionUE4"), CachePayload.UEVersion.FileVersionUE4);
	MetaWriter.AddInteger(ANSITEXTVIEW("FileVersionUE5"), CachePayload.UEVersion.FileVersionUE5);
	MetaWriter.AddInteger(ANSITEXTVIEW("LicenseeUEVersion"), CachePayload.LicenseeUEVersion);
	MetaWriter.BeginArray(ANSITEXTVIEW("CustomVersions"));
	for (const FCustomVersion& CustomVersion : CachePayload.CustomVersions.GetAllVersions())
	{
		MetaWriter.BeginObject();
		MetaWriter.AddUuid(ANSITEXTVIEW("Key"), CustomVersion.Key);
		MetaWriter.AddInteger(ANSITEXTVIEW("Version"), CustomVersion.Version);
		MetaWriter.EndObject();
	}
	MetaWriter.EndArray();
	if (SourceModel.CacheMeshDescriptionTrianglesCount != MAX_uint32 && SourceModel.CacheMeshDescriptionVerticesCount != MAX_uint32)
	{
		MetaWriter.AddInteger(ANSITEXTVIEW("Triangles"), SourceModel.CacheMeshDescriptionTrianglesCount);
		MetaWriter.AddInteger(ANSITEXTVIEW("Vertices"), SourceModel.CacheMeshDescriptionVerticesCount);
	}
	if (const FMeshDescription* CachedMeshDescription = SourceModel.GetCachedMeshDescription())
	{
		const FBoxSphereBounds Bounds = CachedMeshDescription->GetBounds();
		MetaWriter.BeginArray(ANSITEXTVIEW("Bounds"));
		MetaWriter.AddFloat(Bounds.Origin.X);
		MetaWriter.AddFloat(Bounds.Origin.Y);
		MetaWriter.AddFloat(Bounds.Origin.Z);
		MetaWriter.AddFloat(Bounds.BoxExtent.X);
		MetaWriter.AddFloat(Bounds.BoxExtent.Y);
		MetaWriter.AddFloat(Bounds.BoxExtent.Z);
		MetaWriter.AddFloat(Bounds.SphereRadius);
		MetaWriter.EndArray();
	}
	MetaWriter.EndObject();

	FCacheRecordBuilder RecordBuilder(CacheKey);
	RecordBuilder.AddValue(GetMeshDescriptionValueId(), FValue(MoveTemp(CachePayload.Payload)));
	RecordBuilder.AddValue(GetMeshDescriptionMetaValueId(), FValue::Compress(MetaWriter.Save().GetBuffer()));

	// Probe for an existing record anywhere in the cache hierarchy (Query: no fetch, no
	// propagation) and chain the put from the completion callback on a miss, so the payload
	// upload is skipped whenever the record already exists and nothing here ever blocks on the
	// cache. The callback runs inside the owner's request barrier (IRequestOwner::End), which
	// makes issuing the chained put on the same owner safe, and the owner stays alive while it
	// has active requests, so capturing it by reference is safe for fire-and-forget callers.
	FCacheGetRequest ProbeRequest;
	ProbeRequest.Name = Name;
	ProbeRequest.Key = CacheKey;
	ProbeRequest.Policy = FCacheRecordPolicy(ECachePolicy::Query | ECachePolicy::SkipData);

	GetCache().Get(MakeArrayView(&ProbeRequest, 1), Owner,
		[&Owner, Record = RecordBuilder.Build()](FCacheGetResponse&& Response)
		{
			if (Response.Status != EStatus::Ok)
			{
				const FCachePutRequest PutRequest{ Response.Name, Record };
				GetCache().Put(MakeArrayView(&PutRequest, 1), Owner);
			}
		});
}

} // namespace UE::StaticMesh

#endif // WITH_EDITOR
