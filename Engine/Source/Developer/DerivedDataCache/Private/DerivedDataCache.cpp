// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataCache.h"

namespace UE::DerivedData
{

FCachePutResponse FCachePutRequest::MakeResponse(const EStatus Status) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	return {Name, Record.GetKey(), ApplySkipPolicy(Record, Policy), UserData, Status};
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

FCacheGetResponse FCacheGetRequest::MakeResponse(const EStatus Status) const
{
	return {Name, FCacheRecord(Key), UserData, Status};
}

FCachePutValueResponse FCachePutValueRequest::MakeResponse(const EStatus Status) const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	return {Name, Key, ApplySkipPolicy(Value, Policy), UserData, Status};
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

FCacheGetValueResponse FCacheGetValueRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, {}, UserData, Status};
}

FCacheGetChunkResponse FCacheGetChunkRequest::MakeResponse(const EStatus Status) const
{
	return {Name, Key, Id, RawOffset, 0, {}, {}, UserData, Status};
}

} // UE::DerivedData
