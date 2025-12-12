// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCache.h"
#include "DerivedDataCacheMethod.h"

namespace UE::DerivedData::Private
{

template <typename RequestType>
struct TCacheRequestTraits;

template <>
struct TCacheRequestTraits<FCachePutRequest>
{
	using FRequest = FCachePutRequest;
	using FResponse = FCachePutResponse;
	using FOnComplete = FOnCachePutComplete;
	constexpr static ECacheMethod Method = ECacheMethod::Put;
	constexpr static void (ICache::*Function)(TConstArrayView<FRequest>, IRequestOwner&, FOnComplete&&) = &ICache::Put;
	static const FCacheKey& GetKey(const FCachePutRequest& Request) { return Request.Record.GetKey(); }
};

template <>
struct TCacheRequestTraits<FCacheGetRequest>
{
	using FRequest = FCacheGetRequest;
	using FResponse = FCacheGetResponse;
	using FOnComplete = FOnCacheGetComplete;
	constexpr static ECacheMethod Method = ECacheMethod::Get;
	constexpr static void (ICache::*Function)(TConstArrayView<FRequest>, IRequestOwner&, FOnComplete&&) = &ICache::Get;
	static const FCacheKey& GetKey(const FCacheGetRequest& Request) { return Request.Key; }
};

template <>
struct TCacheRequestTraits<FCachePutValueRequest>
{
	using FRequest = FCachePutValueRequest;
	using FResponse = FCachePutValueResponse;
	using FOnComplete = FOnCachePutValueComplete;
	constexpr static ECacheMethod Method = ECacheMethod::PutValue;
	constexpr static void (ICache::*Function)(TConstArrayView<FRequest>, IRequestOwner&, FOnComplete&&) = &ICache::PutValue;
	static const FCacheKey& GetKey(const FCachePutValueRequest& Request) { return Request.Key; }
};

template <>
struct TCacheRequestTraits<FCacheGetValueRequest>
{
	using FRequest = FCacheGetValueRequest;
	using FResponse = FCacheGetValueResponse;
	using FOnComplete = FOnCacheGetValueComplete;
	constexpr static ECacheMethod Method = ECacheMethod::GetValue;
	constexpr static void (ICache::*Function)(TConstArrayView<FRequest>, IRequestOwner&, FOnComplete&&) = &ICache::GetValue;
	static const FCacheKey& GetKey(const FCacheGetValueRequest& Request) { return Request.Key; }
};

template <>
struct TCacheRequestTraits<FCacheGetChunkRequest>
{
	using FRequest = FCacheGetChunkRequest;
	using FResponse = FCacheGetChunkResponse;
	using FOnComplete = FOnCacheGetChunkComplete;
	constexpr static ECacheMethod Method = ECacheMethod::GetChunks;
	constexpr static void (ICache::*Function)(TConstArrayView<FRequest>, IRequestOwner&, FOnComplete&&) = &ICache::GetChunks;
	static const FCacheKey& GetKey(const FCacheGetChunkRequest& Request) { return Request.Key; }
};

} // UE::DerivedData::Private

namespace UE::DerivedData
{

/** Alias for the response type corresponding to the request type. */
template <typename RequestType> using TCacheResponseFor = typename Private::TCacheRequestTraits<RequestType>::FResponse;

/** Alias for the completion callback type corresponding to the request type. */
template <typename RequestType> using TCacheOnCompleteFor = typename Private::TCacheRequestTraits<RequestType>::FOnComplete;

/** Alias for the cache method corresponding to the request type. */
template <typename RequestType> inline constexpr auto CacheMethodFor = Private::TCacheRequestTraits<RequestType>::Method;

/** Alias for the cache function corresponding to the request type. */
template <typename RequestType> inline constexpr auto CacheFunctionFor = Private::TCacheRequestTraits<RequestType>::Function;

template <typename RequestType>
inline const FCacheKey& GetCacheKey(const RequestType& Request)
{
	return Private::TCacheRequestTraits<RequestType>::GetKey(Request);
}

} // UE::DerivedData
