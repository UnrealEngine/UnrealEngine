// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UbaBase.h"
#include <cmath>
#include <vector>

namespace uba
{
	// Same rule as UnrealBuildTool's UBAHordeSession.GetCoresNeeded
	inline u32 GetCoresNeeded(u32 activeCores, u32 queuedCores, double unservedWeight, double queueThreshold, u32 maxCores, bool atWorkerLimit = false)
	{
		double extraWeight = !atWorkerLimit && unservedWeight > queueThreshold && unservedWeight > 0 ? std::ceil(unservedWeight) : 0; // NaN compares false; a negative weight must not reach the u64 conversion
		u64 extra = extraWeight >= double(maxCores) ? maxCores : u64(extraWeight); // Capped first: converting a larger double is undefined
		u64 needed = u64(activeCores) + queuedCores + extra;
		return needed > maxCores ? maxCores : u32(needed);
	}

	// remaining is -1 when unknown
	struct DemandReport
	{
		u32 needed = 0;
		u32 active = 0;
		u32 queued = 0;
		s64 remaining = -1;
		bool IsZero() const { return needed == 0 && active == 0 && queued == 0 && remaining <= 0; }
	};

	struct DemandInputs
	{
		u32 connectedCores = 0;
		u32 startedCores = 0; // Includes connectedCores
		u32 assignedCores = 0;
		bool hasWeights = false; // False with an older host
		float readyWeight = 0;
		float remainingWeight = 0;
		float queueThreshold = 5;
		u32 targetCoreCount = 0; // Used without weights
		u32 maxCores = 0;
		bool atWorkerLimit = false;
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
			report.needed = in.targetCoreCount < in.maxCores ? in.targetCoreCount : in.maxCores;
		}
		return report;
	}

	constexpr double DemandHeartbeatSeconds = 30.0; // Under the 2 minutes after which Horde drops demand (ComputeService._resourceNeedsMaxAge)
	constexpr u64 DemandChangeThresholdPercent = 10;

	// Same rule as UnrealBuildTool's HordeDemandReporter.ShouldSend. held is null while the last report's outcome is unknown.
	inline bool ShouldSendDemand(const DemandReport* held, double secondsSinceHeld, const DemandReport& next)
	{
		if (!held)
			return true;
		if (next.IsZero() || held->IsZero())
			return next.IsZero() != held->IsZero();
		const u64 change = next.needed > held->needed ? next.needed - held->needed : held->needed - next.needed;
		return (change > 0 && change * 100 >= u64(held->needed) * DemandChangeThresholdPercent) || secondsSinceHeld >= DemandHeartbeatSeconds;
	}

	// Not thread safe; the caller holds a lock around every call
	class DemandState
	{
	public:
		// The caller sends it, then calls Complete, or NotSent if it never left this process
		bool BeginReport(const DemandReport& report, double now, double periodSeconds)
		{
			if (m_closed || m_inFlight || now - m_startTime < periodSeconds)
				return false;
			if (!ShouldSendDemand(Held(), now - m_heldTime, report))
				return false;
			Start(report, now);
			return true;
		}

		void Close() { m_closed = true; }

		// Call once nothing is in flight
		bool BeginFinal(double now)
		{
			const DemandReport zero{ 0, 0, 0, 0 };
			if (!m_closed || m_inFlight || !ShouldSendDemand(Held(), now - m_heldTime, zero))
				return false;
			Start(zero, now);
			return true;
		}

		void NotSent()
		{
			if (!m_inFlight)
				return;
			m_inFlight = false;
			m_heldKnown = m_heldKnownBefore;
			m_startTime = m_startTimeBefore;
		}

		// Not accepted: the outcome is unknown, so the next report goes regardless
		void Complete(bool accepted)
		{
			if (!m_inFlight)
				return;
			m_inFlight = false;
			if (accepted)
			{
				m_held = m_pending;
				m_heldKnown = true;
				m_heldTime = m_startTime;
			}
		}

		bool GiveUpIfOverdue(double now, double timeoutSeconds)
		{
			if (!m_inFlight || now - m_startTime <= timeoutSeconds)
				return false;
			Complete(false);
			return true;
		}

		bool IsInFlight() const { return m_inFlight; }

	private:
		const DemandReport* Held() const { return m_heldKnown ? &m_held : nullptr; }

		void Start(const DemandReport& report, double now)
		{
			m_inFlight = true;
			m_pending = report;
			m_startTimeBefore = m_startTime;
			m_startTime = now;
			m_heldKnownBefore = m_heldKnown;
			m_heldKnown = false; // A report whose response is lost may still have landed
		}

		DemandReport m_held{ 0, 0, 0, 0 }; // While m_heldKnown
		DemandReport m_pending;
		double m_heldTime = 0;
		double m_startTime = -1e30;
		double m_startTimeBefore = -1e30;
		bool m_heldKnown = true;
		bool m_heldKnownBefore = true;
		bool m_inFlight = false;
		bool m_closed = false;
	};

	// A report still running counts as not accepted; Horde ignores it if it lands after the zero.
	// waitInFlight and sendZero run outside the lock and return whether Horde accepted.
	template<typename WithLock, typename WaitInFlight, typename SendZero>
	bool FinishDemand(DemandState& state, double now, const WithLock& withLock, const WaitInFlight& waitInFlight, const SendZero& sendZero)
	{
		bool inFlight = false;
		withLock([&]() { state.Close(); inFlight = state.IsInFlight(); });
		if (inFlight)
		{
			const bool accepted = waitInFlight();
			withLock([&]() { state.Complete(accepted); });
		}
		bool owed = false;
		withLock([&]() { owed = state.BeginFinal(now); });
		if (!owed)
			return true;
		const bool accepted = sendZero();
		withLock([&]() { state.Complete(accepted); });
		return accepted;
	}

	// A request not served hands its index back, so a retry asks under the same id. Not thread safe.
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
		std::vector<u32> m_free;
		u32 m_next = 0;
	};
}
