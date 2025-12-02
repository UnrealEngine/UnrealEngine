// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataSerialization.h"

#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheMethod.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"

namespace UE::DerivedData
{

FCbWriter& operator<<(FCbWriter& Writer, const FCacheGetRequest& Request)
{
	SaveToCompactBinary(Writer, Request);
	return Writer;
}

FCbWriter& operator<<(FCbWriter& Writer, const FCacheGetValueRequest& Request)
{
	SaveToCompactBinary(Writer, Request);
	return Writer;
}

FCbWriter& operator<<(FCbWriter& Writer, const FCacheGetChunkRequest& Request)
{
	SaveToCompactBinary(Writer, Request);
	return Writer;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveMetaToCompactBinary(FCbWriter& Writer, const FCbObject& Meta, EMetaSaveFormat MetaFormat, FSaveAttachmentFn SaveAttachment)
{
	if (Meta)
	{
		if (MetaFormat == EMetaSaveFormat::Object)
		{
			Writer.AddObject(ANSITEXTVIEW("Meta"), Meta);
		}
		else
		{
			FCbAttachment MetaAttachment(Meta);
			Writer.AddObjectAttachment(ANSITEXTVIEW("MetaHash"), MetaAttachment.GetHash());
			Writer.AddInteger(ANSITEXTVIEW("MetaSize"), MetaAttachment.AsObject().GetSize());
			if (SaveAttachment)
			{
				SaveAttachment(MoveTemp(MetaAttachment));
			}
		}
	}
}

bool LoadMetaFromCompactBinary(FCbFieldView Field, FCbObject& OutMeta, FLoadAttachmentFn LoadAttachment)
{
	if (const FCbObjectView MetaView = Field[ANSITEXTVIEW("Meta")].AsObjectView())
	{
		OutMeta = FCbObject::Clone(MetaView);
		return true;
	}
	else if (LoadAttachment)
	{
		const FIoHash MetaHash = Field[ANSITEXTVIEW("MetaHash")].AsHash();
		const uint64 MetaSize = Field[ANSITEXTVIEW("MetaSize")].AsUInt64(MAX_uint64);
		if (!MetaHash.IsZero() && MetaSize != MAX_uint64)
		{
			FCbObject Meta = LoadAttachment(MetaHash).AsObject();
			if (Meta.GetSize() == MetaSize)
			{
				OutMeta = MoveTemp(Meta);
				return true;
			}
		}
	}
	return false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveToCompactBinary(FCbWriter& Writer, const FCachePutRequest& Request, const FCachePutResponse* Response, FSaveAttachmentFn SaveAttachment)
{
	check(!Response || Request.Record.GetKey() == Response->Key);
	check(!Response || Request.UserData == Response->UserData);
	Writer.BeginObject();
	if (!Request.Name.IsEmpty())
	{
		Writer << ANSITEXTVIEW("Name") << Request.Name;
	}
	SaveToCompactBinary(Writer, Request.Record, EMetaSaveFormat::Attachment, SaveAttachment);
	if (!Request.Policy.IsDefault())
	{
		Writer << ANSITEXTVIEW("Policy") << Request.Policy;
	}
	if (Request.UserData != 0)
	{
		Writer << ANSITEXTVIEW("UserData") << Request.UserData;
	}
	if (Response && Response->Status != EStatus::Ok)
	{
		Writer << ANSITEXTVIEW("Status") << Response->Status;
	}
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, TOptional<FCachePutRequest>& OutRequest, FLoadAttachmentFn LoadAttachment)
{
	FOptionalCacheRecord Record;
	if (!LoadFromCompactBinary(Field, Record, LoadAttachment))
	{
		OutRequest.Reset();
		return false;
	}
	OutRequest = FCachePutRequest{.Record = MoveTemp(Record).Get()};
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutRequest->Name);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutRequest->Policy);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutRequest->UserData, 0);
	return bOk;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCachePutResponse& OutResponse)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutResponse.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutResponse.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutResponse.UserData, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Status")], OutResponse.Status, EStatus::Ok);
	return bOk;
}

void SaveToCompactBinary(FCbWriter& Writer, const FCacheGetRequest& Request, const FCacheGetResponse* Response, FSaveAttachmentFn SaveAttachment)
{
	check(!Response || Request.Key == Response->Record.GetKey());
	check(!Response || Request.UserData == Response->UserData);
	Writer.BeginObject();
	if (!Request.Name.IsEmpty())
	{
		Writer << ANSITEXTVIEW("Name") << Request.Name;
	}
	Writer << ANSITEXTVIEW("Key") << Request.Key;
	if (Response)
	{
		SaveMetaToCompactBinary(Writer, Response->Record.GetMeta(), EMetaSaveFormat::Attachment, SaveAttachment);
		if (const TConstArrayView<FValueWithId> Values = Response->Record.GetValues(); !Values.IsEmpty())
		{
			Writer.BeginArray(ANSITEXTVIEW("Values"));
			for (const FValueWithId& Value : Values)
			{
				SaveToCompactBinary(Writer, Value, SaveAttachment);
			}
			Writer.EndArray();
		}
	}
	if (!Request.Policy.IsDefault())
	{
		Writer << ANSITEXTVIEW("Policy") << Request.Policy;
	}
	if (Request.UserData != 0)
	{
		Writer << ANSITEXTVIEW("UserData") << Request.UserData;
	}
	if (Response && Response->Status != EStatus::Ok)
	{
		Writer << ANSITEXTVIEW("Status") << Response->Status;
	}
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheGetRequest& OutRequest)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutRequest.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutRequest.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutRequest.Policy);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutRequest.UserData, 0);
	return bOk;
}

bool LoadFromCompactBinary(FCbFieldView Field, TOptional<FCacheGetResponse>& OutResponse, FLoadAttachmentFn LoadAttachment)
{
	FOptionalCacheRecord Record;
	if (!LoadFromCompactBinary(Field, Record, LoadAttachment))
	{
		return false;
	}
	OutResponse = FCacheGetResponse{.Record = MoveTemp(Record).Get()};
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutResponse->Name);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutResponse->UserData, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Status")], OutResponse->Status, EStatus::Ok);
	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveToCompactBinary(FCbWriter& Writer, const FCachePutValueRequest& Request, const FCachePutValueResponse* Response, FSaveAttachmentFn SaveAttachment)
{
	check(!Response || Request.Key == Response->Key);
	check(!Response || Request.UserData == Response->UserData);
	Writer.BeginObject();
	if (!Request.Name.IsEmpty())
	{
		Writer << ANSITEXTVIEW("Name") << Request.Name;
	}
	Writer << ANSITEXTVIEW("Key") << Request.Key;
	if (Request.Value != FValue::Null)
	{
		Writer.SetName(ANSITEXTVIEW("Value"));
		SaveToCompactBinary(Writer, Request.Value, SaveAttachment);
	}
	if (Request.Policy != ECachePolicy::Default)
	{
		Writer << ANSITEXTVIEW("Policy") << Request.Policy;
	}
	if (Request.UserData != 0)
	{
		Writer << ANSITEXTVIEW("UserData") << Request.UserData;
	}
	if (Response && Response->Status != EStatus::Ok)
	{
		Writer << ANSITEXTVIEW("Status") << Response->Status;
	}
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FCachePutValueRequest& OutRequest, FLoadAttachmentFn LoadAttachment)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutRequest.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutRequest.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Value")], OutRequest.Value, LoadAttachment);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutRequest.Policy, ECachePolicy::Default);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutRequest.UserData, 0);
	return bOk;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCachePutValueResponse& OutResponse)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutResponse.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutResponse.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutResponse.UserData, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Status")], OutResponse.Status, EStatus::Ok);
	return bOk;
}

void SaveToCompactBinary(FCbWriter& Writer, const FCacheGetValueRequest& Request, const FCacheGetValueResponse* Response, FSaveAttachmentFn SaveAttachment)
{
	check(!Response || Request.Key == Response->Key);
	check(!Response || Request.UserData == Response->UserData);
	Writer.BeginObject();
	if (!Request.Name.IsEmpty())
	{
		Writer << ANSITEXTVIEW("Name") << Request.Name;
	}
	Writer << ANSITEXTVIEW("Key") << Request.Key;
	if (Response && Response->Value != FValue::Null)
	{
		Writer.SetName(ANSITEXTVIEW("Value"));
		SaveToCompactBinary(Writer, Response->Value, SaveAttachment);
	}
	if (Request.Policy != ECachePolicy::Default)
	{
		Writer << ANSITEXTVIEW("Policy") << Request.Policy;
	}
	if (Request.UserData != 0)
	{
		Writer << ANSITEXTVIEW("UserData") << Request.UserData;
	}
	if (Response && Response->Status != EStatus::Ok)
	{
		Writer << ANSITEXTVIEW("Status") << Response->Status;
	}
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheGetValueRequest& OutRequest)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutRequest.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutRequest.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutRequest.Policy, ECachePolicy::Default);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutRequest.UserData, 0);
	return bOk;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheGetValueResponse& OutResponse, FLoadAttachmentFn LoadAttachment)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutResponse.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutResponse.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Value")], OutResponse.Value, LoadAttachment);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutResponse.UserData, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Status")], OutResponse.Status, EStatus::Ok);
	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveToCompactBinary(FCbWriter& Writer, const FCacheGetChunkRequest& Request, const FCacheGetChunkResponse* Response, FSaveAttachmentFn SaveAttachment)
{
	check(!Response || Request.Key == Response->Key);
	check(!Response || Request.UserData == Response->UserData);
	Writer.BeginObject();
	if (!Request.Name.IsEmpty())
	{
		Writer << ANSITEXTVIEW("Name") << Request.Name;
	}
	Writer << ANSITEXTVIEW("Key") << Request.Key;
	if (Request.Id.IsValid())
	{
		Writer << ANSITEXTVIEW("Id") << Request.Id;
	}
	if (Request.RawOffset != 0)
	{
		Writer << ANSITEXTVIEW("RawOffset") << Request.RawOffset;
	}
	if (Request.RawSize != MAX_uint64)
	{
		Writer << ANSITEXTVIEW("RawSize") << Request.RawSize;
	}
	if (!Request.RawHash.IsZero())
	{
		Writer << ANSITEXTVIEW("RawHash") << Request.RawHash;
	}
	if (Response && !Response->RawHash.IsZero())
	{
		Writer << ANSITEXTVIEW("Value") << FValue(Response->RawHash, Response->RawSize);
		if (SaveAttachment && Response->RawData)
		{
			const FIoHash FragmentHash = FIoHash::HashBuffer(Response->RawData);
			FCbAttachment Attachment(Response->RawData, FragmentHash);
			if (FragmentHash != Response->RawHash)
			{
				Writer.AddAttachment(ANSITEXTVIEW("FragmentHash"), Attachment);
			}
			SaveAttachment(MoveTemp(Attachment));
		}
	}
	if (Request.Policy != ECachePolicy::Default)
	{
		Writer << ANSITEXTVIEW("Policy") << Request.Policy;
	}
	if (Request.UserData != 0)
	{
		Writer << ANSITEXTVIEW("UserData") << Request.UserData;
	}
	if (Response && Response->Status != EStatus::Ok)
	{
		Writer << ANSITEXTVIEW("Status") << Response->Status;
	}
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheGetChunkRequest& OutRequest)
{
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutRequest.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutRequest.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Id")], OutRequest.Id);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("RawOffset")], OutRequest.RawOffset, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("RawSize")], OutRequest.RawSize, MAX_uint64);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("RawHash")], OutRequest.RawHash);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutRequest.Policy, ECachePolicy::Default);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutRequest.UserData, 0);
	return bOk;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheGetChunkResponse& OutResponse, FLoadAttachmentFn LoadAttachment)
{
	FValue Value;
	bool bOk = Field.IsObject();
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Name")], OutResponse.Name);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], OutResponse.Key);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Id")], OutResponse.Id);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("RawOffset")], OutResponse.RawOffset, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("UserData")], OutResponse.UserData, 0);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Value")], Value);
	LoadFromCompactBinary(Field[ANSITEXTVIEW("Status")], OutResponse.Status, EStatus::Ok);
	OutResponse.RawHash = Value.GetRawHash();
	OutResponse.RawSize = Value.GetRawSize();
	if (LoadAttachment && !OutResponse.RawHash.IsZero())
	{
		const FIoHash RawHash = Field[ANSITEXTVIEW("FragmentHash")].AsHash(OutResponse.RawHash);
		const FCbAttachment Attachment = LoadAttachment(RawHash);
		if (FSharedBuffer Data = Attachment.AsBinary())
		{
			OutResponse.RawData = MoveTemp(Data);
		}
		else if (const FCompressedBuffer& CompressedData = Attachment.AsCompressedBinary())
		{
			if (CompressedData.GetRawHash() == OutResponse.RawHash && CompressedData.GetRawSize() == OutResponse.RawSize)
			{
				OutResponse.RawData = CompressedData.Decompress();
			}
		}
	}
	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const FCacheBucket Bucket)
{
	Writer.AddString(Bucket.ToString());
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheBucket& OutBucket)
{
	if (const FUtf8StringView Bucket = Field.AsString(); !Field.HasError() && FCacheBucket::IsValidName(Bucket))
	{
		OutBucket = FCacheBucket(Bucket);
		return true;
	}
	OutBucket.Reset();
	return false;
}

FCbWriter& operator<<(FCbWriter& Writer, const FCacheKey& Key)
{
	Writer.BeginObject();
	Writer << ANSITEXTVIEW("Bucket") << Key.Bucket;
	Writer << ANSITEXTVIEW("Hash") << Key.Hash;
	Writer.EndObject();
	return Writer;
}

bool LoadFromCompactBinary(const FCbFieldView Field, FCacheKey& OutKey)
{
	bool bOk = Field.IsObject();
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Bucket")], OutKey.Bucket);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Hash")], OutKey.Hash);
	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const ECacheMethod Method)
{
	Writer.AddString(WriteToUtf8String<16>(Method));
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, ECacheMethod& OutMethod)
{
	if (TryLexFromString(OutMethod, Field.AsString()))
	{
		return true;
	}
	OutMethod = {};
	return false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const ECachePolicy Policy)
{
	Writer.AddString(WriteToUtf8String<64>(Policy));
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, ECachePolicy& OutPolicy, const ECachePolicy Default)
{
	if (TryLexFromString(OutPolicy, Field.AsString()))
	{
		return true;
	}
	OutPolicy = Default;
	return false;
}

FCbWriter& operator<<(FCbWriter& Writer, const FCacheValuePolicy& Policy)
{
	Writer.BeginObject();
	Writer << ANSITEXTVIEW("Id") << Policy.Id;
	Writer << ANSITEXTVIEW("Policy") << Policy.Policy;
	Writer.EndObject();
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheValuePolicy& OutPolicy)
{
	bool bOk = Field.IsObject();
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Id")], OutPolicy.Id);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Policy")], OutPolicy.Policy, ECachePolicy::Default);
	return bOk;
}

FCbWriter& operator<<(FCbWriter& Writer, const FCacheRecordPolicy& Policy)
{
	Writer.BeginObject();
	Writer << ANSITEXTVIEW("BasePolicy") << Policy.GetBasePolicy();
	if (!Policy.IsUniform())
	{
		Writer.BeginArray(ANSITEXTVIEW("ValuePolicies"));
		for (const FCacheValuePolicy& Value : Policy.GetValuePolicies())
		{
			Writer << Value;
		}
		Writer.EndArray();
	}
	Writer.EndObject();
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, FCacheRecordPolicy& OutPolicy)
{
	ECachePolicy BasePolicy;
	if (!LoadFromCompactBinary(Field[ANSITEXTVIEW("BasePolicy")], BasePolicy, ECachePolicy::Default))
	{
		OutPolicy = {};
		return false;
	}
	FCacheRecordPolicyBuilder Builder(BasePolicy);

	for (FCbFieldView Value : Field[ANSITEXTVIEW("ValuePolicies")])
	{
		FCacheValuePolicy ValuePolicy;
		if (!LoadFromCompactBinary(Value, ValuePolicy) ||
			ValuePolicy.Id.IsNull() ||
			EnumHasAnyFlags(ValuePolicy.Policy, ~FCacheValuePolicy::PolicyMask))
		{
			OutPolicy = {};
			return false;
		}
		Builder.AddValuePolicy(ValuePolicy);
	}

	OutPolicy = Builder.Build();
	return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SaveToCompactBinary(FCbWriter& Writer, const FCacheRecord& Record, EMetaSaveFormat MetaFormat, FSaveAttachmentFn SaveAttachment)
{
	Writer << ANSITEXTVIEW("Key") << Record.GetKey();

	SaveMetaToCompactBinary(Writer, Record.GetMeta(), MetaFormat, SaveAttachment);

	if (const TConstArrayView<FValueWithId> Values = Record.GetValues(); !Values.IsEmpty())
	{
		Writer.BeginArray(ANSITEXTVIEW("Values"));
		for (const FValueWithId& Value : Values)
		{
			SaveToCompactBinary(Writer, Value, SaveAttachment);
		}
		Writer.EndArray();
	}
}

bool LoadFromCompactBinary(FCbFieldView Field, FOptionalCacheRecord& OutRecord, FLoadAttachmentFn LoadAttachment)
{
	FCacheKey Key;
	if (!LoadFromCompactBinary(Field[ANSITEXTVIEW("Key")], Key))
	{
		return false;
	}

	FCacheRecordBuilder Builder(Key);

	FCbObject Meta;
	if (LoadMetaFromCompactBinary(Field, Meta, LoadAttachment))
	{
		Builder.SetMeta(MoveTemp(Meta));
	}

	for (FCbFieldView ValueField : Field[ANSITEXTVIEW("Values")])
	{
		FValueWithId Value;
		if (!LoadFromCompactBinary(ValueField, Value, LoadAttachment))
		{
			return false;
		}
		Builder.AddValue(Value);
	}

	OutRecord = Builder.Build();
	return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const EPriority Priority)
{
	Writer.AddString(WriteToUtf8String<16>(Priority));
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, EPriority& OutPriority, const EPriority Default)
{
	if (TryLexFromString(OutPriority, Field.AsString()))
	{
		return true;
	}
	OutPriority = Default;
	return false;
}

FCbWriter& operator<<(FCbWriter& Writer, const EStatus Status)
{
	Writer.AddString(WriteToUtf8String<16>(Status));
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, EStatus& OutStatus, const EStatus Default)
{
	if (TryLexFromString(OutStatus, Field.AsString()))
	{
		return true;
	}
	OutStatus = Default;
	return false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const FValue& Value)
{
	SaveToCompactBinary(Writer, Value);
	return Writer;
}

void SaveToCompactBinary(FCbWriter& Writer, const FValue& Value, FSaveAttachmentFn SaveAttachment)
{
	if (SaveAttachment && Value.GetData())
	{
		SaveAttachment(FCbAttachment(Value.GetData()));
	}
	Writer.BeginObject();
	Writer.AddBinaryAttachment(ANSITEXTVIEW("RawHash"), Value.GetRawHash());
	Writer.AddInteger(ANSITEXTVIEW("RawSize"), Value.GetRawSize());
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FValue& OutValue, FLoadAttachmentFn LoadAttachment)
{
	FIoHash RawHash;
	uint64 RawSize = 0;
	bool bOk = Field.IsObject();
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("RawHash")], RawHash);
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("RawSize")], RawSize);
	if (LoadAttachment)
	{
		const FCbAttachment Attachment = LoadAttachment(RawHash);
		const FCompressedBuffer& Compressed = Attachment.AsCompressedBinary();
		if (Compressed.GetRawHash() == RawHash && Compressed.GetRawSize() == RawSize)
		{
			OutValue = FValue(Compressed);
			return bOk;
		}
	}
	OutValue = FValue(RawHash, RawSize);
	return bOk;
}

FCbWriter& operator<<(FCbWriter& Writer, const FValueWithId& Value)
{
	SaveToCompactBinary(Writer, Value);
	return Writer;
}

void SaveToCompactBinary(FCbWriter& Writer, const FValueWithId& Value, FSaveAttachmentFn SaveAttachment)
{
	if (SaveAttachment && Value.GetData())
	{
		SaveAttachment(FCbAttachment(Value.GetData()));
	}
	Writer.BeginObject();
	Writer.AddObjectId(ANSITEXTVIEW("Id"), Value.GetId());
	Writer.AddBinaryAttachment(ANSITEXTVIEW("RawHash"), Value.GetRawHash());
	Writer.AddInteger(ANSITEXTVIEW("RawSize"), Value.GetRawSize());
	Writer.EndObject();
}

bool LoadFromCompactBinary(FCbFieldView Field, FValueWithId& OutValue, FLoadAttachmentFn LoadAttachment)
{
	FValueId Id;
	FValue Value;
	bool bOk = Field.IsObject();
	bOk &= LoadFromCompactBinary(Field[ANSITEXTVIEW("Id")], Id);
	bOk &= LoadFromCompactBinary(Field, Value, LoadAttachment);
	OutValue = FValueWithId(Id, MoveTemp(Value));
	return bOk;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FCbWriter& operator<<(FCbWriter& Writer, const FValueId& Id)
{
	Writer.AddObjectId(Id);
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, FValueId& OutId)
{
	if (const FCbObjectId ObjectId = Field.AsObjectId(); !Field.HasError())
	{
		OutId = ObjectId;
		return true;
	}
	OutId.Reset();
	return false;
}

} // UE::DerivedData
