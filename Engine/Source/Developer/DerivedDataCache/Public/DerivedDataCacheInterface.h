// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "Containers/StringView.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheModule.h"

class FDerivedDataCacheUsageStats;
class FDerivedDataCacheStatsNode;
class IDDCCleanup;
struct FDerivedDataCacheResourceStat;
struct FDerivedDataCacheSummaryStats;
struct FDerivedDataCacheVerificationStats;
struct FAnalyticsEventAttribute;

/**
 * Interface for the derived data cache
 * This API is fully threadsafe.
 */
class FDerivedDataCacheInterface
{
public:
	virtual ~FDerivedDataCacheInterface() = default;

	//--------------------
	// High Level Interface
	//--------------------

	PRAGMA_DISABLE_DEPRECATION_WARNINGS

	/**
	 * Synchronously checks the cache and if the item is present, it returns the cached results, otherwise tells the deriver to build the data and then updates the cache
	 * @param	DataDeriver	plugin to produce cache key and in the event of a miss, return the data.
	 * @param	bDataWasBuilt if non-null, set to true if the data returned had to be built instead of retrieved from the DDC. Used for stat tracking.
	 * @return	true if the data was retrieved from the cache or the deriver built the data sucessfully. false can only occur if the plugin returns false.
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with BuildLegacyCacheKey() to keep the existing key. "
		"On a miss, build the data and store it with PutValue().")
	virtual bool GetSynchronous(class FDerivedDataPluginInterface* DataDeriver, TArray<uint8>& OutData, bool* bDataWasBuilt = nullptr) = 0;

	/**
	 * Starts the async process of checking the cache and if the item is present, retrieving the cached results, otherwise telling the deriver to build the data and then updating the cache
	 * If the plugin does not support threading, all of the above will be completed before the call returns.
	 * @param	DataDeriver	plugin to produce cache key and in the event of a miss, return the data.
	 * @return	a handle that can be used for PollAsynchronousCompletion, WaitAsynchronousCompletion and GetAsynchronousResults
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with BuildLegacyCacheKey() and an FRequestOwner in place of the handle. "
		"On a miss, build the data and store it with PutValue().")
	virtual uint32 GetAsynchronous(class FDerivedDataPluginInterface* DataDeriver) = 0;

	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/** 
	 * Polls a previous GetAsynchronous get for completion.
	 * @param	Handle	Handle returned from GetAsynchronous.
	 * @return			true if the build / retrieve is complete and the results can be obtained.
	**/
	UE_DEPRECATED(6.0, "Use FRequestOwner::Poll() on the owner of a UE::DerivedData::GetCache().GetValue() request.")
	virtual bool PollAsynchronousCompletion(uint32 Handle) = 0;
	/** 
	 * Blocks the current thread until an previous GetAsynchronous request is ready
	 * @param	Handle	Handle returned from GetAsynchronous.
	**/
	UE_DEPRECATED(6.0, "Use FRequestOwner::Wait() on the owner of a UE::DerivedData::GetCache().GetValue() request.")
	virtual void WaitAsynchronousCompletion(uint32 Handle) = 0;
	/** 
	 * Retrieves the results from an async lookup / build. MUST only be called after the results are known to be ready by one of the aforementioned calls.
	 * @param	Handle	Handle returned from GetAsynchronous.
	 * @param	OutData	Array to receive the output results.
	 * @param	bDataWasBuilt if non-null, set to true if the data returned had to be built instead of retrieved from the DDC. Used for stat tracking.
	 * @return			true if the data was retrieved from the cache or the deriver built the data successfully. false can only occur if the plugin returns false.
	**/
	UE_DEPRECATED(6.0, "Read the value in the callback of a UE::DerivedData::GetCache().GetValue() request. "
		"Store it in a slot that outlives the request, and read the slot after FRequestOwner::Wait() or Poll().")
	virtual bool GetAsynchronousResults(uint32 Handle, TArray<uint8>& OutData, bool* bDataWasBuilt = nullptr) = 0;
	UE_DEPRECATED(6.0, "Read the value in the callback of a UE::DerivedData::GetCache().GetValue() request. "
		"Store it in a slot that outlives the request, and read the slot after FRequestOwner::Wait() or Poll().")
	virtual bool GetAsynchronousResults(uint32 Handle, TArray64<uint8>& OutData, bool* bDataWasBuilt = nullptr) = 0;

	//--------------------------
	// Low Level Static Helpers
	//--------------------------

	/**
	 * Returns true if character is valid in a DDC cache key without escaping
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::BuildLegacyCacheKeyString() or BuildLegacyCacheKey() to build a sanitized legacy key.")
	static bool IsValidCacheChar(const TCHAR C)
	{
		return UE::DerivedData::Private::ValidLegacyCacheKeyChars.Contains(C);
	}

	/**
	 * Static function to make sure a cache key contains only legal characters by using an escape
	 * @param CacheKey							Cache key to sanitize
	 * @return									Sanitized cache key
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::BuildLegacyCacheKeyString() or BuildLegacyCacheKey() to build a sanitized legacy key.")
	static FString SanitizeCacheKey(const TCHAR* CacheKey)
	{
		FString Out;
		UE::DerivedData::Private::AppendSanitizedLegacyCacheKey(Out, FStringView(CacheKey));
		return Out;
	}

	/** 
	 * Static function to build a cache key out of the plugin name, versions and plugin specific info
	 * @param PluginName						Name of the derived data type
	 * @param VersionString						Version string of the derived data
	 * @param PluginSpecificCacheKeySuffix		GUIDS and / or Hashes, etc to uniquely identify the specific cache entry
	 * @return									Assembled cache key
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::BuildLegacyCacheKey(), or BuildLegacyCacheKeyString() if the key string itself is needed. Both produce the same key.")
	static FString BuildCacheKey(const TCHAR* PluginName, const TCHAR* VersionString, const TCHAR* PluginSpecificCacheKeySuffix)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return BuildCacheKey(FStringView(PluginName), FStringView(VersionString), FStringView(PluginSpecificCacheKeySuffix));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	UE_DEPRECATED(6.0, "Use UE::DerivedData::BuildLegacyCacheKey(), or BuildLegacyCacheKeyString() if the key string itself is needed. Both produce the same key.")
	static FString BuildCacheKey(FStringView PluginName, FStringView VersionString, FStringView PluginSpecificCacheKeySuffix)
	{
		FString Out;
		Out.Reserve(PluginName.Len() + 1 + VersionString.Len() + 1 + PluginSpecificCacheKeySuffix.Len());
		UE::DerivedData::Private::AppendLegacyCacheKeyString(Out, PluginName, VersionString, PluginSpecificCacheKeySuffix);
		return Out;
	}

	//--------------------
	// Low Level Interface
	//--------------------

	/**
	 * Synchronously checks the cache and if the item is present, it returns the cached results, otherwise it returns false.
	 *
	 * @param	CacheKey		Key to identify the data.
	 * @param	DebugContext	A string used to describe the data being generated. Typically the path to the object that it is generated from is sufficient.
	 * @return	true if the data was retrieved from the cache.
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with ConvertLegacyCacheKey(CacheKey) and an FRequestOwner with EPriority::Blocking.")
	virtual bool GetSynchronous(const TCHAR* CacheKey, TArray<uint8>& OutData, FStringView DebugContext) = 0;
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with ConvertLegacyCacheKey(CacheKey) and an FRequestOwner with EPriority::Blocking.")
	virtual bool GetSynchronous(const TCHAR* CacheKey, TArray64<uint8>& OutData, FStringView DebugContext) = 0;

	/**
	 * Starts the async process of checking the cache and if the item is present, retrieving the cached results.
	 *
	 * @param	CacheKey		Key to identify the data.
	 * @param	DebugContext	A string used to describe the data being generated. Typically the path to the object that it is generated from is sufficient.
	 * @return	A handle that can be used for PollAsynchronousCompletion, WaitAsynchronousCompletion, and GetAsynchronousResults.
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with ConvertLegacyCacheKey(CacheKey) and an FRequestOwner with EPriority::Normal in place of the handle.")
	virtual uint32 GetAsynchronous(const TCHAR* CacheKey, FStringView DebugContext) = 0;

	/**
	 * Puts data into the cache. This is fire-and-forget and typically asynchronous.
	 *
	 * @param	CacheKey	Key to identify the data
	 * @param	Data		Data to put in the cache under this key
	 * @param	DataContext	A string used to describe the data being generated. Typically the path to the object that it is generated from is sufficient.
	**/
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().PutValue() with ConvertLegacyCacheKey(CacheKey). "
		"Use ECachePolicy::Store in place of bPutEvenIfExists = true.")
	virtual void Put(const TCHAR* CacheKey, TArrayView64<const uint8> Data, FStringView DataContext, bool bPutEvenIfExists = false) = 0;

	/**
	 * Hint that the data associated with the key is transient and may be optionally purged from the cache.
	 * @param	CacheKey	Key that is associated with transient data.
	 */
	UE_DEPRECATED(6.0, "MarkTransient has no effect. Remove the call.")
	virtual void MarkTransient(const TCHAR* CacheKey) = 0;

	/**
	 * Returns true if the data associated with the key is likely to exist in the cache.
	 * Even if this function returns true, a get for this key may still fail!
	 * @param	CacheKey	Key to see if data probably exists.
	 */
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with ConvertLegacyCacheKey(CacheKey) and ECachePolicy::Query | ECachePolicy::SkipData.")
	virtual bool CachedDataProbablyExists(const TCHAR* CacheKey) = 0;

	/**
	 * Returns whether the data associated with each key is likely to exist in the cache.
	 * Even if this function returns true, a get for one of the keys may still fail!
	 * @param	CacheKeys	Keys to see if data probably exists.
	 * @return				A bit array with bits indicating whether the data for the corresponding key will probably be found
	 */
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with one request per key, ConvertLegacyCacheKey() and ECachePolicy::Query | ECachePolicy::SkipData.")
	virtual TBitArray<> CachedDataProbablyExistsBatch(TConstArrayView<FString> CacheKeys) = 0;

	/**
	 * Returns true if the data associated with each key is likely to exist in the cache.
	 * Even if this function returns true, a get for one of the keys may still fail!
	 * @param	CacheKeys	Keys to see if data probably exists.
	 */
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with one request per key, ConvertLegacyCacheKey() and ECachePolicy::Query | ECachePolicy::SkipData.")
	virtual bool AllCachedDataProbablyExists(TConstArrayView<FString> CacheKeys) = 0;

	/**
	 * Synchronous attempt to make sure the cached data will be available as optimally as possible.
	 *
	 * @param	CacheKeys		Keys to identify the data.
	 * @param	DebugContext	A string used to describe the data being generated. Typically the path to the object that it is generated from is sufficient.
	 * @return					true if the data will probably be found in a fast backend on a future request.
	 */
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().GetValue() with one request per key, ConvertLegacyCacheKey() and ECachePolicy::Default | ECachePolicy::SkipData.")
	virtual bool TryToPrefetch(TConstArrayView<FString> CacheKeys, FStringView DebugContext) = 0;

	//--------------------
	// System Interface
	//--------------------

	/**
	 * Are there any async DDC requests in progress?
	 */
	virtual bool AnyAsyncRequestsRemaining() const = 0;

	/**
	 * Wait for all outstanding async DDC operations to complete.
	 */
	UE_DEPRECATED(6.0, "Use UE::DerivedData::GetCache().WaitForIdle(). Call SetShuttingDown() first in place of bShutdown = true.")
	virtual void WaitForQuiescence(bool bShutdown = false) = 0;

	/**
	 * Retrieve the name of the graph used when configuring DDC
	 */
	virtual const TCHAR* GetGraphName() const = 0;

	/**
	 * Retrieve the name of the 'default' graph, which may or may not be the active graph currently.
	 */
	virtual const TCHAR* GetDefaultGraphName() const = 0;

	/**
	 * Are we currently using the default graph configuration?
	 */
	bool IsDefaultGraph() const { return TStringView<TCHAR>(GetGraphName()).Equals(GetDefaultGraphName()); }

	//--------------------
	// UsageStats Interface
	//--------------------

	/**
	 * Retrieve usage stats by the DDC
	 */
	virtual void GatherUsageStats(TMap<FString, FDerivedDataCacheUsageStats>& UsageStats) = 0;

	/**
	 * Retrieve usage stats by the DDC
	 */
	UE_DEPRECATED(4.27, "This overload of GatherUsageStats is temporary. Please use other overload.")
	virtual TSharedRef<FDerivedDataCacheStatsNode> GatherUsageStats() const = 0;

	virtual void GatherResourceStats(TArray<FDerivedDataCacheResourceStat>& DDCResourceStats) const = 0;

	virtual void GatherSummaryStats(FDerivedDataCacheSummaryStats& DDCSummaryStats) const = 0;

	/**
	 * Retrieve stats about the integrity of DDC data vs generated data
	 */
	UE_INTERNAL virtual void GatherVerificationStats(FDerivedDataCacheVerificationStats& OutStats) const = 0;
};
