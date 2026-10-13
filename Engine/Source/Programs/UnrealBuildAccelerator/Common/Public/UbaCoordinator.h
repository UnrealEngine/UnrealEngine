// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaLogWriter.h"
#include <cmath>
#include <vector>

namespace uba
{
	struct CoordinatorCreateInfo
	{
		const tchar* workDir = nullptr;
		const tchar* binariesDir = nullptr;
		u32 maxCoreCount = 0;
		bool logging = false;
	};

	class Coordinator
	{
	public:
		using AddClientCallback = bool(void* userData, const tchar* ip, u16 port, const tchar* crypto);
		virtual void SetAddClientCallback(AddClientCallback* callback, void* userData) = 0;
		virtual void SetTargetCoreCount(u32 count) = 0;

		using UpdateStatusCallback = void(void* userData, const tchar* status);
		virtual void SetUpdateStatusCallback(UpdateStatusCallback* callback, void* userData) {}

		using LogCallback = void(void* userData, LogEntryType type, const tchar* str);
		virtual void SetLogCallback(LogCallback* callback, void* userData) {}

		virtual bool RequestCacheServer(tchar* outEndpoint, u32 outEndpointCapacity, Guid& outSessionKey, bool& outWriteAccess) { return false; }

		// Tells the coordinator that no more agents should be requested. Subsequent
		// SetTargetCoreCount calls become no-ops. Called before the coordinator-update
		// loop is shut down so a final in-flight SetTargetCoreCount returns immediately
		// instead of spawning new agents whose connect we'll then have to abort.
		virtual void Stop() {}
	};

	// This is how the function signatures creating/destroying the coordinator module needs to exported
	using UbaCreateCoordinatorFunc = Coordinator*(const CoordinatorCreateInfo& info);
	using UbaDestroyCoordinatorFunc = void(Coordinator* coordinator);
	using UbaGetCoordinatorStatusLinkFunc = bool(Coordinator* coordinator, tchar* outLink, u32 outLinkCapacity);

	// Optional export: weight of remote work that could run now, of all remote-capable work left (including work blocked on dependencies),
	// the ready weight below which no more helpers are asked for, and the most cores the host will ask for, for the coordinator to report as demand.
	// An export rather than a virtual so that any mix of host and coordinator binaries keeps working.
	using UbaSetCoordinatorDemandWeightsFunc = void(Coordinator* coordinator, float readyWeight, float remainingWeight, float queueThreshold, u32 maxCoreCount);

	// Cores a session needs: held plus starting helpers, plus ready remote work they won't absorb once it is past the threshold, capped at maxCores.
	// At the worker limit no more helpers are asked for, so ready work beyond what is held is not demand. Same rule as UnrealBuildTool's UBAHordeSession.GetCoresNeeded.
	inline u32 GetCoresNeeded(u32 activeCores, u32 queuedCores, double unservedWeight, double queueThreshold, u32 maxCores, bool atWorkerLimit = false)
	{
		double extraWeight = !atWorkerLimit && unservedWeight > queueThreshold && unservedWeight > 0 ? std::ceil(unservedWeight) : 0; // NaN compares false; a negative threshold must not let a negative weight reach the u64 conversion
		u64 extra = extraWeight >= double(maxCores) ? maxCores : u64(extraWeight); // Capped first: converting a larger double is undefined
		u64 needed = u64(activeCores) + queuedCores + extra;
		return needed > maxCores ? maxCores : u32(needed);
	}

	// When a coordinator should send its demand to its server. A zero report goes whenever the server may hold non-zero demand for the session,
	// including after a report whose outcome is unknown; once one was accepted, only again on the heartbeat. A non-zero one goes when nothing
	// non-zero was accepted since the last accepted zero, after any report whose outcome is unknown, on a 10% change in cores needed, or on a
	// heartbeat. Same rule as UnrealBuildTool, so the server sees both clients alike.
	inline bool ShouldSendDemand(u32 coresNeeded, u32 sentCoresNeeded, bool sentAnyDemand, bool sentDemandIsZero, bool demandMayBeHeld, bool lastDemandUncertain, double secondsSinceSent, bool demandIsZero, double heartbeatSeconds = 30.0)
	{
		if (demandIsZero)
			return demandMayBeHeld && (!sentDemandIsZero || lastDemandUncertain || secondsSinceSent >= heartbeatSeconds);
		if (!sentAnyDemand || sentDemandIsZero || lastDemandUncertain)
			return true;
		if (coresNeeded != sentCoresNeeded && (coresNeeded == 0 || sentCoresNeeded == 0 || (coresNeeded > sentCoresNeeded ? coresNeeded - sentCoresNeeded : sentCoresNeeded - coresNeeded) * 10ull >= sentCoresNeeded))
			return true;
		return secondsSinceSent >= heartbeatSeconds;
	}

	// One demand report: cores needed now, on connected helpers, on helpers not connected yet, and all remote-capable work left (-1 if unknown)
	struct DemandReport
	{
		u32 needed = 0;
		u32 active = 0;
		u32 queued = 0;
		s64 remaining = -1;
		bool IsZero() const { return needed == 0 && active == 0 && queued == 0 && remaining <= 0; }
	};

	// What a coordinator knows about its session, from the host and from its own helpers
	struct DemandInputs
	{
		u32 connectedCores = 0; // On helpers connected to the host
		u32 startedCores = 0; // On helpers started, connected or not; includes connectedCores
		u32 assignedCores = 0; // On helpers assigned but not started yet
		bool hasWeights = false; // False with a host too old to report weights
		float readyWeight = 0;
		float remainingWeight = 0;
		float queueThreshold = 5;
		u32 targetCoreCount = 0; // The host's own request count, used when it reports no weights
		u32 maxCores = 0;
		bool atWorkerLimit = false; // No more helpers will be asked for
	};

	inline DemandReport MakeDemandReport(const DemandInputs& in)
	{
		DemandReport report;
		report.active = in.connectedCores;
		report.queued = in.assignedCores + (in.startedCores > in.connectedCores ? in.startedCores - in.connectedCores : 0);
		if (in.hasWeights)
		{
			report.needed = GetCoresNeeded(report.active, report.queued, double(in.readyWeight) - report.queued, in.queueThreshold, in.maxCores, in.atWorkerLimit);
			double remaining = in.remainingWeight > 0 ? std::ceil(double(in.remainingWeight)) : 0;
			report.remaining = remaining > in.maxCores ? s64(in.maxCores) : s64(remaining);
		}
		else
		{
			report.needed = in.targetCoreCount < in.maxCores ? in.targetCoreCount : in.maxCores; // Remaining stays unknown
		}
		return report;
	}

	// The resource keys a report is sent as, in the contract UnrealBuildTool uses. Remaining is left out when unknown.
	template<typename AddFunc>
	void ForEachDemandResource(const DemandReport& report, const AddFunc& add)
	{
		add(TC("LogicalCores"), report.needed);
		add(TC("LogicalCoresActive"), report.active);
		add(TC("LogicalCoresQueued"), report.queued);
		if (report.remaining >= 0)
			add(TC("LogicalCoresRemaining"), u32(report.remaining));
	}

	// Pacing of demand reports, the same as UnrealBuildTool's: one report in flight at a time, sent state recorded only once the
	// server accepted it, and once closed only the final zero goes out. Not thread safe; the caller holds a lock around every call.
	class DemandState
	{
	public:
		static constexpr double LateWriteSeconds = 30.0; // A report given up on is assumed unable to land once it started this long ago
		static constexpr double RetryBaseSeconds = 5.0; // Wait after a report that was not accepted, doubled per failure in a row
		static constexpr double RetryMaxSeconds = 30.0;

		// True if this report should be sent now. The caller sends it and then calls Complete.
		bool BeginReport(const DemandReport& report, double now)
		{
			if (m_closed || m_inFlight || now - m_failTime < RetryDelaySeconds())
				return false;
			if (!ShouldSendDemand(report.needed, m_sentNeeded, m_sentAny, m_sentZero, m_mayBeHeld, m_lastUncertain, now - m_sentTime, report.IsZero()))
				return false;
			Start(report, now);
			return true;
		}

		// No more reports after this, except the final zero
		void Close() { m_closed = true; }

		// The report Begin* started could not be sent at all, so nothing about what the server holds changed
		void NotSent()
		{
			if (!m_inFlight)
				return;
			m_inFlight = false;
			m_mayBeHeld = m_mayBeHeldBefore;
		}

		// True, and the report counted as not accepted, if it has been in flight for longer than timeoutSeconds. The caller stops waiting for it.
		bool GiveUpIfOverdue(double now, double timeoutSeconds)
		{
			if (!m_inFlight || now - m_pendingTime <= timeoutSeconds)
				return false;
			Complete(false);
			return true;
		}

		// The server has said it ignores a report older than one it holds
		void SetServerOrdersReports(bool orders) { m_serverOrders = orders; }
		bool ServerOrdersReports() const { return m_serverOrders; }
		// The server may hold non-zero demand for this session: after an accepted zero, only if a report given up on earlier may still overtake it
		bool MayBeHeld() const { return m_mayBeHeld; }

		// True if the final zero should be sent now: something non-zero reached, or may have reached, the server, and no zero since was accepted.
		// Call once nothing is in flight.
		bool BeginFinal(double now)
		{
			if (!m_closed || m_inFlight || !m_mayBeHeld)
				return false;
			Start(DemandReport{ 0, 0, 0, 0 }, now);
			return true;
		}

		// accepted: the server accepted the report. Anything else (failed, or a wait for it that ran out) is resent by the next report,
		// and a non-zero one is still zeroed on finish, since it may have landed.
		void Complete(bool accepted)
		{
			if (!m_inFlight)
				return;
			m_inFlight = false;
			if (!accepted)
			{
				m_lastUncertain = true;
				++m_failures;
				m_failTime = m_pendingTime;
				if (!m_pending.IsZero())
				{
					m_lateWritePossible = true;
					m_lateWriteTime = m_pendingTime > m_lateWriteTime ? m_pendingTime : m_lateWriteTime;
				}
				return;
			}
			m_failures = 0;
			m_lastUncertain = false;
			m_sentNeeded = m_pending.needed;
			m_sentAny = true;
			m_sentZero = m_pending.IsZero();
			m_sentTime = m_pendingTime;
			if (m_sentZero)
			{
				// Otherwise the zero goes again on the heartbeat, after any late write of the earlier report, and the late write stays possible until then
				if (!m_pendingMayBeOvertaken)
				{
					m_mayBeHeld = false;
					m_lateWritePossible = false;
				}
			}
		}

		bool IsInFlight() const { return m_inFlight; }

	private:
		void Start(const DemandReport& report, double now)
		{
			m_inFlight = true;
			m_pending = report;
			m_pendingTime = now;
			// A server that does not order reports may still write an earlier non-zero report this client gave up on, after this zero
			m_pendingMayBeOvertaken = report.IsZero() && m_lateWritePossible && !m_serverOrders && now - m_lateWriteTime < LateWriteSeconds;
			m_mayBeHeldBefore = m_mayBeHeld;
			if (!report.IsZero())
				m_mayBeHeld = true; // Even if this one fails: the server may store it and the response be lost
		}

		DemandReport m_pending;
		double m_pendingTime = 0;
		double m_sentTime = 0;
		u32 m_sentNeeded = 0;
		bool m_sentAny = false;
		bool m_sentZero = false;
		bool m_inFlight = false;
		bool m_closed = false;
		bool m_mayBeHeld = false; // The server may hold non-zero demand for this session
		bool m_mayBeHeldBefore = false; // m_mayBeHeld before the report in flight started
		bool m_lastUncertain = false; // The last report failed or its wait ran out, so whether the server stored it is unknown
		bool m_serverOrders = false;
		bool m_pendingMayBeOvertaken = false;
		bool m_lateWritePossible = false; // A non-zero report was given up on since the last accepted zero that nothing could overtake
		double m_lateWriteTime = 0; // When the latest report given up on started
		u32 m_failures = 0; // Reports in a row not accepted
		double m_failTime = 0; // When the latest of them started

		double RetryDelaySeconds() const
		{
			if (!m_failures)
				return 0;
			double delay = RetryBaseSeconds * double(1ull << (m_failures > 4 ? 4 : m_failures - 1));
			return delay < RetryMaxSeconds ? delay : RetryMaxSeconds;
		}
	};

	// How a wait for a report in flight ended
	enum class DemandWait : u8
	{
		Accepted, // It finished and the server accepted it
		NotAccepted, // It finished, failed or cancelled
		StillRunning, // It did not finish even after being cancelled
	};

	// Shutdown: let a report in flight finish, then send the final zero if one is owed, retrying once if the server does not accept it.
	// Against a server without sequence numbers the zero is not sent while the report it waits on is still running, since that server keeps
	// whichever lands last. A server that orders reports ignores the earlier one if it lands later, so the zero goes regardless. A report given
	// up on earlier (GiveUpIfOverdue) may still land after the zero on a server without sequence numbers; then this returns false although
	// the zero was accepted, since nothing can correct it once the session is closed.
	// withLock(f) runs f under the lock the caller guards state with. waitInFlight() waits, bounded, for the report in flight, cancelling it if it
	// takes too long. sendZero() sends the zero and returns whether the server accepted it. Both run outside the lock.
	// True if nothing was owed or the server accepted the zero.
	template<typename WithLock, typename WaitInFlight, typename SendZero>
	bool FinishDemand(DemandState& state, double now, const WithLock& withLock, const WaitInFlight& waitInFlight, const SendZero& sendZero)
	{
		bool inFlight = false;
		withLock([&]() { state.Close(); inFlight = state.IsInFlight(); });
		if (inFlight)
		{
			const DemandWait result = waitInFlight();
			bool giveUp = false;
			withLock([&]()
				{
					giveUp = result == DemandWait::StillRunning && !state.ServerOrdersReports();
					if (!giveUp)
						state.Complete(result == DemandWait::Accepted); // A report still running counts as not accepted: it may yet land
				});
			if (giveUp)
				return false;
		}
		for (u32 attempt = 0; attempt != 2; ++attempt)
		{
			bool owed = false;
			withLock([&]() { owed = state.BeginFinal(now); });
			if (!owed)
				return true;
			const bool accepted = sendZero();
			bool settled = false;
			withLock([&]() { state.Complete(accepted); settled = !state.MayBeHeld(); });
			if (accepted)
				return settled; // Sending it again would not help: the late write can land after any zero
		}
		return false;
	}

	// Request ids for helper allocations. A request that was not served hands its index back, so a retry asks under the same id
	// and the server sees one waiting request rather than a new one per attempt. Not thread safe.
	class RequestIndexPool
	{
	public:
		u32 Acquire()
		{
			if (m_free.empty())
				return m_next++;
			size_t lowest = 0;
			for (size_t i = 1; i != m_free.size(); ++i)
				if (m_free[i] < m_free[lowest])
					lowest = i;
			u32 index = m_free[lowest];
			m_free[lowest] = m_free.back();
			m_free.pop_back();
			return index;
		}
		void Release(u32 index) { m_free.push_back(index); }

	private:
		std::vector<u32> m_free; // std rather than uba::Vector: this header is also built inside Unreal modules
		u32 m_next = 0;
	};
}
