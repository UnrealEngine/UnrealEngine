// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaHash.h"
#include "UbaHttpServer.h"
#include "UbaLogger.h"
#include "UbaMap.h"
#include "UbaStringBuffer.h"
#include "UbaUnorderedMap.h"

namespace uba
{
	class CompactCasKeyTable;
	class Config;
	class NetworkServer;
	class StorageServer;
	struct BinaryReader;
	struct BinaryWriter;
	struct CacheBucket;
	struct CacheEntry;
	struct CacheEntries;
	struct ConnectionInfo;

	struct CacheServerCreateInfo
	{
		CacheServerCreateInfo(StorageServer& s, const tchar* rd, LogWriter& w = g_consoleLogWriter) : storage(s), rootDir(rd), logWriter(w) {}

		// Storage server
		StorageServer& storage;

		// Root dir
		const tchar* rootDir = nullptr;

		// Log writer
		LogWriter& logWriter;

		// Will check cache entry inputs of they depend on cas files that have been deleted
		bool checkInputsForDeletedCas = true;

		// The time cache entries will stay around after they were last used in hours (defaults to two days)
		// Set to zero to never expire
		u64 expirationTimeSeconds = 2*24*60*60;

		// The amount of reserved memory used per bucket when doing maintenance
		u64 maintenanceReserveSize = 256ull * 1024 * 1024;

		// Max size of cas bucket. When within 2mb it will start decreasing expiry time by one hour
		u64 bucketCasTableMaxSize = 32ull * 1024 * 1024;

		void Apply(Config& config);
	};

	class CacheServer
	{
	public:
		CacheServer(const CacheServerCreateInfo& info);
		~CacheServer();

		bool Load(bool validateBuckets);
		bool Save();

		void SetForceFullMaintenance();

		void PrintStatusLine(const tchar* additionalInfo);
		bool RunMaintenance(bool force, bool allowSave, const Function<bool()>& shouldExit);

		bool ShouldShutdown();

		// Web handler serving CacheMessageType_HttpRequest (UbaCli cacheproxy tunnel).
		// UbaCacheService registers its router here and also uses it for -http directly.
		void SetWebRequestHandler(const HttpServer::RequestHandler& handler);
		void SetVersionInfo(const tchar* version); // shown on the web page

		void WriteStatusJson(Vector<char>& out);
		void WriteClientsJson(Vector<char>& out, u32 maxHistory);
		void WriteBucketsJson(Vector<char>& out);
		void WriteMaintenanceJson(Vector<char>& out, u32 maxCount);
		void DisconnectClient(u32 clientId);
		void RemoveClientHistory(u32 clientId);
		void RequestBucketDelete(u64 bucketId); // Queued; performed by next maintenance (which is forced)
		void RequestMaintenance(); // Forces a maintenance run on the next poll
		void RequestCasValidation(); // Performed by next maintenance (which is forced). Normalized cas entries are skipped
		void RequestBadCasDelete(); // Deletes the bad cas files found by the last validation

	private:
		using Bucket = CacheBucket;

		bool RunMaintenanceInternal(const Function<bool()>& shouldExit, bool allowSave);
		bool SaveBucket(Bucket& bucket, Vector<u8>& temp);
		bool SaveNoLock();
		bool SaveDbNoLock();
		bool DeleteEmptyBuckets();
		void OnDisconnected(u32 clientId);

		struct Connection;
		struct ConnectionBucket;

		ConnectionBucket& GetConnectionBucket(const ConnectionInfo& connectionInfo, BinaryReader& reader, u32* outClientVersion = nullptr);
		Bucket& GetBucket(BinaryReader& reader, const tchar* reason);
		Bucket& GetBucket(u64 id, const tchar* reason, bool addCommon = true);
		u32 GetBucketWorkerCount();

		bool HandleMessage(const ConnectionInfo& connectionInfo, u8 messageType, BinaryReader& reader, BinaryWriter& writer);
		bool HandleStoreEntry(ConnectionBucket& bucket, BinaryReader& reader, BinaryWriter& writer, u32 clientVersion, u32 clientId);
		bool HandleStoreEntryDone(const ConnectionInfo& connectionInfo, BinaryReader& reader);
		bool HandleFetchPathTable(BinaryReader& reader, BinaryWriter& writer);
		bool HandleFetchCasTable(BinaryReader& reader, BinaryWriter& writer);
		bool HandleFetchPathTable2(BinaryReader& reader, BinaryWriter& writer);
		bool HandleFetchCasTable2(BinaryReader& reader, BinaryWriter& writer);
		bool HandleFetchEntries(BinaryReader& reader, BinaryWriter& writer, u32 clientId);
		bool HandleReportUsedEntry(BinaryReader& reader, BinaryWriter& writer, u32 clientId);
		bool HandleExecuteCommand(BinaryReader& reader, BinaryWriter& writer);
		bool HandleHttpRequest(BinaryReader& reader, BinaryWriter& writer);

		MutableLogger m_logger;
		NetworkServer& m_server;
		StorageServer& m_storage;

		StringBuffer<MaxPath> m_rootDir;

		Atomic<u32> m_addsSinceMaintenance = 0;
		Atomic<u64> m_cacheKeyFetchCount = 0;
		Atomic<u64> m_cacheKeyHitCount = 0;
		Atomic<bool> m_isRunningMaintenance = false;
		Atomic<bool> m_bucketIsOverflowing = false;
		Atomic<bool> m_forceMaintenance = false;

		Futex m_bucketsLock;
		Map<u64, Bucket> m_buckets;

		Futex m_connectionsLock;
		Map<u32, Connection> m_connections;

		struct ClientHistory
		{
			u32 id = 0;
			u32 clientVersion = 0;
			bool readonly = false;
			u64 connectDurationMs = 0;
			u64 disconnectTime = 0;
			u64 storeEntryCount = 0;
			u64 fetchEntryCount = 0;
			u64 fetchEntryHitCount = 0;
			u64 sendBytes = 0;
			u64 recvBytes = 0;
			u32 peakConnections = 0;
			TString hint;
			const tchar* reason = nullptr; // static string; why the server dropped the client (empty = client closed normally)
		};
		static constexpr u32 MaxClientHistory = 200;
		Vector<ClientHistory> m_clientHistory; // newest first, guarded by m_connectionsLock

		Futex m_pendingBucketDeletesLock;
		UnorderedSet<u64> m_pendingBucketDeletes;

		struct MaintenanceEntry
		{
			u64 startTime = 0;
			u64 durationMs = 0;
			u32 entriesAdded = 0;
			u64 deletedCasCount = 0;
			u64 deletedEntryCount = 0;
			u64 expiredEntryCount = 0;
			u64 casCount = 0;
			u64 casTotalBytes = 0;
			u64 bucketCount = 0;
			u64 totalEntryCount = 0;
			u64 oldestEntryMs = 0;
			u64 longestUnusedMs = 0;
		};
		static constexpr u32 MaxMaintenanceHistory = 100;
		Futex m_maintenanceHistoryLock;
		Vector<MaintenanceEntry> m_maintenanceHistory; // newest first

		Atomic<bool> m_validateCasRequested;
		Atomic<u64> m_lastCasValidationTime; // 0 = never ran
		Atomic<u64> m_lastCasValidationDurationMs;
		Atomic<u64> m_lastCasValidationBad;
		Atomic<u64> m_lastCasValidationTotal;
		Vector<TString> m_lastCasValidationBadFiles; // guarded by m_maintenanceHistoryLock, capped

		Atomic<u64> m_corruptStoreRejects; // store messages rejected due to corrupt/out-of-bounds data
		Atomic<u64> m_versionMismatchCount; // connects refused due to network version mismatch

		HttpServer::RequestHandler m_webRequestHandler;
		TString m_versionInfo;

		UnorderedSet<CasKey> m_trackedDeletes;

		Atomic<bool> m_shutdownRequested = false;
		Atomic<u64> m_totalEntryCount = 0;

		u64 m_maintenanceReserveSize = 0;
		u64 m_bucketCasTableMaxSize = 0;
		u64 m_creationTime = 0;
		u64 m_bootTime = 0;
		u64 m_lastMaintenance = 0;
		u64 m_longestMaintenance = 0;
		u64 m_expirationTimeSeconds = 0;
		u32 m_peakConnectionCount = 0; // reset by every maintenance stats report
		Atomic<u32> m_peakConnectionCountSinceBoot;
		bool m_dbfileDirty = false;

		bool m_checkInputsForDeletedCas = true;

		bool m_shouldWipe = false;
		bool m_forceAllSteps = false;

		StringKey m_statusLineKey;

		CacheServer(const CacheServer&) = delete;
		CacheServer& operator=(const CacheServer&) = delete;
	};
}