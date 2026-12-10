// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Shared helpers for the GrpcCore loopback tests.
//
// The loopback transport (and its stream push API) deliver every event on the FTSTicker
// core ticker — the exact async path a real backend uses — so a test that wants to observe
// a result must pump the ticker. Each logical step (StartStream -> handler runs; each
// PushResponseHeaders / PushResponseMessage / PushClose) is scheduled as a one-shot ticker
// delegate, and pushes scheduled FROM INSIDE the handler land on the FOLLOWING tick. So a
// handful of ticks drains a whole call. PumpTickerUntil() ticks until a predicate (typically
// "the TFuture is ready") is satisfied or a tick budget is exhausted.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Templates/Function.h"

namespace GrpcTest
{
	// Advances the FTSTicker once with a fixed delta. One tick fires all currently-scheduled
	// one-shot delegates; work those delegates schedule runs on the NEXT call.
	inline void TickOnce(float DeltaSeconds = 1.0f / 60.0f)
	{
		FTSTicker::GetCoreTicker().Tick(DeltaSeconds);
	}

	// Ticks until Predicate() returns true or MaxTicks is reached. Returns true if the predicate
	// was satisfied. A generous default budget covers the deepest loopback sequence
	// (StartStream -> handler -> headers -> N messages -> close, each a tick apart).
	inline bool PumpTickerUntil(TFunctionRef<bool()> Predicate, int32 MaxTicks = 64)
	{
		for (int32 Tick = 0; Tick < MaxTicks; ++Tick)
		{
			if (Predicate())
			{
				return true;
			}
			TickOnce();
		}
		return Predicate();
	}

	// Silences a log category below Fatal for a scope, then restores its verbosity: for a test that triggers a
	// Warning or Error log on purpose. Horde flags those lines even when every test passes.
	class FScopedLogSuppression
	{
	public:
		explicit FScopedLogSuppression(FLogCategoryBase& InCategory)
			: Category(InCategory)
			, PreviousVerbosity(InCategory.GetVerbosity())
		{
			Category.SetVerbosity(ELogVerbosity::Fatal);
		}
		~FScopedLogSuppression()
		{
			Category.SetVerbosity(PreviousVerbosity);
		}
		UE_NONCOPYABLE(FScopedLogSuppression);

	private:
		FLogCategoryBase& Category;
		ELogVerbosity::Type PreviousVerbosity;
	};

	// Pumps the ticker until Future is ready (or the budget runs out), then returns it ready-or-not.
	template <typename T>
	bool PumpUntilReady(const TFuture<T>& Future, int32 MaxTicks = 64)
	{
		return PumpTickerUntil([&Future]() { return Future.IsReady(); }, MaxTicks);
	}
}
