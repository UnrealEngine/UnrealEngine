// Copyright Epic Games, Inc. All Rights Reserved.
// UE59 WEB-9: the engine side of the page contract (PLAN.md 2.10; POL-2 extends it, POL-10 adds the boot phases).
//
// Events the page receives (window.dispatchEvent), all present in Shipping:
//   ue-first-frame   the first frame presented after the startup level loaded (old name: ue-engine-ready)
//   ue-ready         the game is ready: the cover may lift (old names: ue-site-ready, ue-interactive); the console line
//                    "UE_RUN READY" goes out at the same time, for builds whose log reaches the page
//   ue-progress      {fraction}: loading of the startup level, 0..1
// The default ready rule: web.ReadyFrames frames (default 5) presented after the startup level loaded, with no package still
// loading asynchronously and no hold. A game that has more to do before the player sees it holds the ready signal:
//   FWasmPageBridge::HoldReady(TEXT("MyIntro"));  ...  FWasmPageBridge::ReleaseReady(TEXT("MyIntro"));
// or turns the rule off (web.ReadyRule 0) and calls FWasmPageBridge::MarkReady() itself.

#pragma once

#include "CoreMinimal.h"

class WASMPAGE_API FWasmPageBridge
{
public:
	/** Says the game is ready now (once; later calls do nothing). Game thread. */
	static void MarkReady();

	/** True once the ready signal went out. */
	static bool IsReady();

	/** Keeps the default rule from sending the ready signal until every hold is released. Game thread. */
	static void HoldReady(FName Reason);
	static void ReleaseReady(FName Reason);

	/** Dispatches a page event with no detail. EventName must be a string literal (the page reads it later, on the browser's
	 *  main thread). */
	static void DispatchEvent(const char* EventName);

	/** Dispatches 'ue-exit' {code}: the page shows its end card (code 0) or an error card. The bridge sends it at engine exit. */
	static void DispatchExit(int32 Code);

	/** Dispatches a page event with detail {fraction}. EventName must be a string literal. */
	static void DispatchProgress(const char* EventName, double Fraction);
};
