// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualLogger/VisualLogger.h"
#include "Editor/EditorEngineDelegates.h"
#include "AI/NavDataGenerator.h"
#include "AI/NavigationSystemBase.h"
#include "AutoRTFM.h"
#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "EngineStats.h"
#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "Logging/LogCategory.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UnrealEngine.h"
#include "VisualLogger/VisualLoggerBinaryFileDevice.h"
#include "VisualLogger/VisualLoggerCustomVersion.h"
#include "VisualLogger/VisualLoggerDebugSnapshotInterface.h"
#include "VisualLogger/VisualLoggerImmediateRenderSink.h"
#include "VisualLogger/VisualLoggerTraceDevice.h"

#if WITH_EDITOR
#include "Editor/IEditorEngineProvider.h"
#include "Editor/IEditorWorldProvider.h"
#include "Misc/App.h"
#else
#include "Engine/Engine.h"
#include "Serialization/CustomVersion.h"
#endif

DEFINE_LOG_CATEGORY(LogVisual);

// Defined in VisualLoggerTypes.cpp.
// Referenced here so the per-owner entry pool is attributed to the same LLM tag as the entries' array buffers.
LLM_DECLARE_TAG(VisualLoggerEntry);

#if UE_DEBUG_RENDERING_ENABLED

// Immediate-render machinery: callable in any build that compiles UE_DEBUG_RENDERING_ENABLED, including recording-disabled builds.
// The static holds the runtime toggle; sinks are owned by their implementer modules and registered through IModularFeatures.
// std::atomic with memory_order_relaxed: the toggle is a pure on/off switch; reads on the shape hot path do not need to synchronize anything else.
std::atomic<bool> FVisualLogger::bImmediateRenderEnabled{ false };

void FVisualLogger::SetImmediateRenderEnabled(const bool bInImmediateRenderEnabled)
{
	bImmediateRenderEnabled.store(bInImmediateRenderEnabled, std::memory_order_relaxed);
}

// Per-Owner immediate-render filter state.
// TSet + lock stay file-local to keep heavy container types out of the public header.
std::atomic<bool> FVisualLogger::bImmediateRenderSelectedObjectsOnly{ false };
namespace UE::VisualLogger::Private
{
static FTransactionallySafeRWLock GImmediateRenderSelectedObjectsLock;
static TSet<FObjectKey> GImmediateRenderSelectedObjects;
} // namespace UE::VisualLogger::Private

void FVisualLogger::SetImmediateRenderObjectFilter(const TConstArrayView<TNotNull<const UObject*>> SelectedObjects, const bool bEnabled)
{
	using namespace UE::VisualLogger::Private;

	// Empty allow-set otherwise suppresses every shape, contradicting the doc-contract that empty IDs draw everything.
	const bool bEffectivelyEnabled = bEnabled && !SelectedObjects.IsEmpty();

	if (bEffectivelyEnabled)
	{
		// Resolve redirect chains at push time so the hot path is a single TSet::Contains with no chain walk.
		// Staleness: the published set is a push-time snapshot; redirect registrations and destructions after it need a re-push.
		TSet<FObjectKey> SelectedKeys;
		SelectedKeys.Reserve(SelectedObjects.Num());
		for (const TNotNull<const UObject*> Object : SelectedObjects)
		{
			SelectedKeys.Add(FObjectKey(Object));
		}

		TSet<FObjectKey> ExpandedSet = SelectedKeys;

#if UE_DEBUG_RECORDING_ENABLED
		// Scoped so the redirect lock is released before the publication lock below is acquired; the two never nest.
		{
			FVisualLogger& Logger = Get();
			UE::TReadScopeLock RedirectLock(Logger.RedirectRWLock);
			// Empty map: nothing to expand.
			if (!Logger.ChildToOwnerMap.IsEmpty())
			{
				// One growth if every entry hits (each selection, its terminal owner, and every map key).
				ExpandedSet.Reserve(2 * SelectedKeys.Num() + Logger.ChildToOwnerMap.Num());

				// Resolve each selection up to its terminal owner first, which is what makes selecting a pawn cover its controller.
				for (const TNotNull<const UObject*> Object : SelectedObjects)
				{
					const UObject* const Terminal = Logger.FindRedirectionInternal(Object);
					if (Terminal != nullptr)
					{
						ExpandedSet.Add(FObjectKey(Terminal));
					}
				}

				// Expand downward from the selections and their terminal owners; that pulls in the intermediate hops and the siblings sharing the selection's timeline.
				const TSet<FObjectKey> ExpansionRoots = ExpandedSet;
				for (const TPair<FObjectKey, TWeakObjectPtr<const UObject>>& Pair : Logger.ChildToOwnerMap)
				{
					const UObject* const Child = Pair.Key.ResolveObjectPtr();
					if (Child == nullptr)
					{
						continue;
					}
					const UObject* const Resolved = Logger.FindRedirectionInternal(Child);
					if (Resolved != nullptr && ExpansionRoots.Contains(FObjectKey(Resolved)))
					{
						ExpandedSet.Add(Pair.Key);
					}
				}
			}
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		// Populate before flipping the atomic so a reader observing enabled=true sees the fully-populated set.
		{
			UE::TWriteScopeLock WriteLock(GImmediateRenderSelectedObjectsLock);
			GImmediateRenderSelectedObjects = MoveTemp(ExpandedSet);
		}
		bImmediateRenderSelectedObjectsOnly.store(true, std::memory_order_release);
	}
	else
	{
		// Flip the atomic off before clearing so a stale reader sees the full prior set rather than an empty-set false-negative.
		bImmediateRenderSelectedObjectsOnly.store(false, std::memory_order_release);
		UE::TWriteScopeLock WriteLock(GImmediateRenderSelectedObjectsLock);
		GImmediateRenderSelectedObjects.Reset();
	}
}

bool FVisualLogger::ShouldImmediateRenderForOwner(const UObject* Object)
{
	using namespace UE::VisualLogger::Private;
	if (!bImmediateRenderSelectedObjectsOnly.load(std::memory_order_acquire))
	{
		return true;
	}
	if (Object == nullptr)
	{
		return false;
	}

	// Redirect chain was resolved at push time; the hot path never touches the redirect map.
	UE::TReadScopeLock ReadLock(GImmediateRenderSelectedObjectsLock);
	return GImmediateRenderSelectedObjects.Contains(FObjectKey(Object));
}

// Immediate-render primary verbosity-filter toggle.
// When false (default), ResolveAndCheckFilter ignores the per-category RenderingMaxVerbosity cap and dispatches every verbosity to the immediate-render sinks.
// When true, the cap (seeded from FLogCategoryBase::GetVerbosity() at first touch) is honored.
// bShouldRender and the legacy block-all/allow-list still apply in both states.
std::atomic<bool> FVisualLogger::bUseVerbosityFilterWhenRenderingValue{ false };

bool FVisualLogger::IsUsingVerbosityFilterWhenRendering()
{
	return bUseVerbosityFilterWhenRenderingValue.load(std::memory_order_relaxed);
}

void FVisualLogger::SetUseVerbosityFilterWhenRenderingState(const bool bUse)
{
	bUseVerbosityFilterWhenRenderingValue.store(bUse, std::memory_order_relaxed);
}

namespace UE::VisualLogger::Private
{

/**
 * Cached snapshot of the registered IVisualLoggerImmediateRenderSink modular features.
 *
 * IModularFeatures' lookup helpers (GetModularFeatureImplementationCount + GetModularFeatureImplementation) each take an internal critical section and do an FName-keyed TMultiMap scan.
 * That cost is acceptable on init paths but unacceptable on the hot shape-submission path where each *LogfImpl can fire thousands of times per frame.
 *
 * This cache subscribes to IModularFeatures::OnModularFeatureRegistered/Unregistered once at first use and maintains a TArray of currently-registered sinks behind a single FTransactionallySafeRWLock.
 *
 * Hot path takes a SHORT-LIVED read-lock to copy the sink list into a small inline-allocated TArray, then RELEASES the lock before invoking each sink's Draw* method.
 * The release-before-invoke pattern matters for two reasons:
 *  1. FRWLock on Windows wraps SRWLOCK, which does not allow recursive same-thread reads. Holding the read lock across Draw* would UB if the sink fired any nested shape macro on the same thread.
 *  2. Shape macros may execute inside an AutoRTFM transaction; FTransactionallySafeRWLock cooperates with the transactional runtime so the read-acquire/release pair is correctly tracked.
 *
 * Snapshot allocation cost: TInlineAllocator<4> stores up to 4 pointers in the local; typical deployments have 0-2 sinks so the snapshot never heap-allocates.
 */
class FImmediateRenderSinkCache
{
public:
	static FImmediateRenderSinkCache& Get()
	{
		static FImmediateRenderSinkCache Inst;
		return Inst;
	}

	using FSinkSnapshot = TArray<IVisualLoggerImmediateRenderSink*, TInlineAllocator<4>>;

	// Copy the registered sinks into a small inline TArray.
	// Caller iterates the snapshot WITHOUT holding the cache lock.
	// Safe to call from any thread, including from inside an AutoRTFM transaction.
	FSinkSnapshot CopyActiveSinks() const
	{
		UE::TReadScopeLock<FTransactionallySafeRWLock> Lock(SinksLock);
		return FSinkSnapshot(Sinks);
	}

private:
	FImmediateRenderSinkCache()
	{
		IModularFeatures& Features = IModularFeatures::Get();

		// Subscribe BEFORE taking SinksLock.
		// The reverse order is an ABBA window with concurrent RegisterModularFeature: that path takes the IModularFeatures critical section, then
		// invokes Broadcast on the multicast delegate which takes the delegate's spinlock, then calls into our handler (which wants SinksLock).
		// If we held SinksLock while AddRaw'ing (which also touches the delegate spinlock under contention) two threads could acquire the locks in opposite orders.
		RegisteredHandle = Features.OnModularFeatureRegistered().AddRaw(this, &FImmediateRenderSinkCache::OnFeatureRegistered);
		UnregisteredHandle = Features.OnModularFeatureUnregistered().AddRaw(this, &FImmediateRenderSinkCache::OnFeatureUnregistered);

		// Prime the cache under the write-lock.
		// Any registration that arrived after our subscription is serialized through the handler (which also takes SinksLock as a writer);
		// AddUnique deduplicates the case where a feature was both visible to the prime scan AND fired its registration handler.
		UE::TWriteScopeLock<FTransactionallySafeRWLock> Lock(SinksLock);
		const FName FeatureName = IVisualLoggerImmediateRenderSink::GetModularFeatureName();
		const int32 Count = Features.GetModularFeatureImplementationCount(FeatureName);
		Sinks.Reserve(Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (IModularFeature* Feature = Features.GetModularFeatureImplementation(FeatureName, Index))
			{
				Sinks.AddUnique(static_cast<IVisualLoggerImmediateRenderSink*>(Feature));
			}
		}
	}

	~FImmediateRenderSinkCache()
	{
		// Unsubscribe before our state (FRWLock, TArray, FDelegateHandles) gets destructed.
		// Note: this only closes the window when the IModularFeatures singleton outlives this cache.
		// If IModularFeatures has already been destructed, IModularFeatures::Get() returns a reference to dead storage and Remove() is UB;
		// we rely on Core (which owns IModularFeatures) outliving Engine (which owns this cache) at process teardown.
		IModularFeatures& Features = IModularFeatures::Get();
		Features.OnModularFeatureRegistered().Remove(RegisteredHandle);
		Features.OnModularFeatureUnregistered().Remove(UnregisteredHandle);
	}

	void OnFeatureRegistered(const FName& Type, IModularFeature* Feature)
	{
		if (Type == IVisualLoggerImmediateRenderSink::GetModularFeatureName())
		{
			UE::TWriteScopeLock<FTransactionallySafeRWLock> Lock(SinksLock);
			Sinks.AddUnique(static_cast<IVisualLoggerImmediateRenderSink*>(Feature));
		}
	}

	void OnFeatureUnregistered(const FName& Type, IModularFeature* Feature)
	{
		if (Type == IVisualLoggerImmediateRenderSink::GetModularFeatureName())
		{
			UE::TWriteScopeLock<FTransactionallySafeRWLock> Lock(SinksLock);
			Sinks.RemoveSingle(static_cast<IVisualLoggerImmediateRenderSink*>(Feature));
		}
	}

	mutable FTransactionallySafeRWLock SinksLock;
	TArray<IVisualLoggerImmediateRenderSink*> Sinks;
	FDelegateHandle RegisteredHandle;
	FDelegateHandle UnregisteredHandle;
};

} // UE::VisualLogger::Private
#endif // UE_DEBUG_RENDERING_ENABLED

#if (UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED)

// Filter API (FVisualLogger::ResolveAndCheckFilter, SetCategory*, SetAll*, ApplyFilter*, Snapshot*) is implemented in VisualLoggerCategoryFilter.cpp.
// Console commands (vislog.filter.*) live in VisualLoggerFilterConsoleCommands.cpp.

// Recording path: build an FVisualLogEntry, dispatch to the registered FVisualLogDevice fan-out (file / trace / etc.).
// Only compiled in when recording is enabled; otherwise expands to nothing so the *LogfImpl bodies still compile cleanly in render-only builds.
#if UE_DEBUG_RECORDING_ENABLED
std::atomic<bool> FVisualLogger::bUseVerbosityFilterWhenRecordingValue{ false };

bool FVisualLogger::IsUsingVerbosityFilterWhenRecording()
{
	return bUseVerbosityFilterWhenRecordingValue.load(std::memory_order_relaxed);
}

void FVisualLogger::SetUseVerbosityFilterWhenRecordingState(const bool bUse)
{
	bUseVerbosityFilterWhenRecordingValue.store(bUse, std::memory_order_relaxed);
}

namespace UE::VisLog::Private
{
	/** Denotes the consecutive run number, giving us the ability to differentiate UObjectName_0 in Run 1 from UObjectName_0 in Run 2 */
	static int32 UniqueRunNumber = 0;

	/** Cached prefix string when using bForceUniqueLogNames (denotes UniqueRunNumber) */
	static FString UniqueLogPrefix;

#if WITH_EDITOR
	namespace EditorOnly
	{
		/** When in Editor, use this TimeStamp as a Base time so our values don't grow too large (and are canonically around 0.0). */
		static std::atomic<double> EditorBaseTimeStamp = 0.0;
	}
#endif // WITH_EDITOR
}

DEFINE_STAT(STAT_VisualLog);

// CollapsedLogfV expands the label format and forwards (CurrentEntry, Buffer) to the SerializeFunc lambda.
// TStringBuilder<512> is skipped (saving the 512-byte stack frame and the AppendV varargs walk) when Fmt is null or empty: many call sites pass TEXT("")
// AND the COLLAPSED_LOGF macro substitutes Fmt with TEXT("") when Flags.bRecordLabel is false.
// Both label-suppression cases collapse to one Fmt[0] test.
// Recording's gating on the global IsRecording() state has already been folded into Flags.bRecord by ResolveAndCheckFilter, so this helper is reached only when the entry should be recorded.
template <typename SerializeFuncType, typename EntryType>
static FORCEINLINE void CollapsedSerializeWithFormattedBuffer(const SerializeFuncType& SerializeFunc, EntryType* Entry, const TCHAR* Fmt, va_list Args)
{
	if (Fmt && Fmt[0] != TEXT('\0'))
	{
		SerializeFunc(Entry, TStringBuilder<512>().AppendV(Fmt, Args).ToString());
	}
	else
	{
		SerializeFunc(Entry, TEXT(""));
	}
}

#if UE_DEBUG_RECORDING_USING_VLOG
template <typename SerializeFuncType>
void FVisualLogger::CollapsedLogfV(const SerializeFuncType& SerializeFunc, const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args)
{
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);

	// Caller already filtered via ResolveAndCheckFilter (its Flags.bRecord gates COLLAPSED_LOGF); ResolveWorldAndEntry only resolves the entry.
	FVisualLogEntry* CurrentEntry = nullptr;
	if (ResolveWorldAndEntry(Object, /*OutWorld=*/ nullptr, &CurrentEntry))
	{
		CollapsedSerializeWithFormattedBuffer(SerializeFunc, CurrentEntry, Fmt, Args);
	}
}

template <typename SerializeFuncType>
void FVisualLogger::CollapsedLogfWithBuffer(const SerializeFuncType& SerializeFunc, const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const TCHAR* PreFormattedBuffer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_CollapsedLogfWithBuffer);
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);

	// Caller has already formatted the label into PreFormattedBuffer; we just route it to the same SerializeFunc the var-arg path uses.
	FVisualLogEntry* CurrentEntry = nullptr;
	if (ResolveWorldAndEntry(Object, /*OutWorld=*/ nullptr, &CurrentEntry))
	{
		SerializeFunc(CurrentEntry, PreFormattedBuffer);
	}
}
#else
template <typename SerializeFuncType>
void FVisualLogger::CollapsedLogfV(const SerializeFuncType& SerializeFunc, const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, va_list Args)
{
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);

	FVisualLogEntry NewEntry;
	FObjectNames Names;
	if (CreateEntryInternal(Object, NewEntry, Names))
	{
		CollapsedSerializeWithFormattedBuffer(SerializeFunc, &NewEntry, Fmt, Args);
		FVisualLoggerTraceDevice::Get().Serialize(Object, Names.Name, Names.DisplayName, Names.ClassName, NewEntry);
	}
}

template <typename SerializeFuncType>
void FVisualLogger::CollapsedLogfWithBuffer(const SerializeFuncType& SerializeFunc, const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const TCHAR* PreFormattedBuffer)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_CollapsedLogfWithBuffer);
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);

	FVisualLogEntry NewEntry;
	FObjectNames Names;
	if (CreateEntryInternal(Object, NewEntry, Names))
	{
		SerializeFunc(&NewEntry, PreFormattedBuffer);
		FVisualLoggerTraceDevice::Get().Serialize(Object, Names.Name, Names.DisplayName, Names.ClassName, NewEntry);
	}
}
#endif // UE_DEBUG_RECORDING_USING_VLOG

// COLLAPSED_LOGF gates on Flags.bRecord (passed in as a parameter to the enclosing *LogfImpl) instead of IsRecording().
// The enclosing function receives Flags pre-computed by ResolveAndCheckFilter, which already folds the global recording state and the per-category filter together.
// Flags.bRecordLabel is folded into the effective format by substituting TEXT("") when labels are suppressed, so CollapsedLogfV needs no additional parameter:
// the same Fmt[0] check that handles empty-literal call sites also handles per-category label suppression.
#define COLLAPSED_LOGF(SerializeSnippet) \
	if (Flags.bRecord) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_Record); \
		const TCHAR* EffectiveFmt = Flags.bRecordLabel ? (Fmt) : TEXT(""); \
		va_list Args; \
		va_start(Args, Fmt); \
		auto SerializeFunc = [&](FVisualLogEntry* CurrentEntry, const TCHAR* Buffer) { SerializeSnippet; }; \
		/* Explicit FVisualLogger:: qualification: CollapsedLogfV is a private static member template defined out-of-line, and clang in some configurations refuses unqualified lookup of a static-member-template from a non-template enclosing member when the deduced template argument is a lambda type. The qualified call always resolves to the class-scope member. */ \
		FVisualLogger::CollapsedLogfV(SerializeFunc, Object, CategoryName, Verbosity, EffectiveFmt, Args); \
		va_end(Args); \
	}

// Recording-side counterpart that consumes a caller-built TStringBuilder<512> instead of re-walking the varargs.
// Paired with UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED so a shape *LogfImpl with both recording and immediate-render outputs walks the format args once.
// SharedBuffer must be a TStringBuilder<512> (or compatible) in the caller's scope; .ToString() returns a stable null-terminated pointer that lives until the builder goes out of scope.
#define COLLAPSED_LOGF_SHARED(SharedBuffer, SerializeSnippet) \
	if (Flags.bRecord) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_Record); \
		const TCHAR* EffectiveBuffer = Flags.bRecordLabel ? (SharedBuffer).ToString() : TEXT(""); \
		auto SerializeFunc = [&](FVisualLogEntry* CurrentEntry, const TCHAR* Buffer) { SerializeSnippet; }; \
		FVisualLogger::CollapsedLogfWithBuffer(SerializeFunc, Object, CategoryName, Verbosity, EffectiveBuffer); \
	}
#else // UE_DEBUG_RECORDING_ENABLED
#define COLLAPSED_LOGF(SerializeSnippet)
#define COLLAPSED_LOGF_SHARED(SharedBuffer, SerializeSnippet)
#endif // UE_DEBUG_RECORDING_ENABLED

// Immediate-render path: when the runtime "immediate-render" mode is on AND the per-category filter allows rendering, forward args to registered IVisualLoggerImmediateRenderSink.
// Skips entry construction, format buffer build, trace serialize, and file output.
// Independent of recording; both can fire on the same call.
// Only compiled in when rendering is enabled; otherwise expands to nothing so the *LogfImpl bodies still compile in recording-only builds.
//
// Flags.bRender is computed by ResolveAndCheckFilter and folds together:
//  (a) IsImmediateRenderEnabled(),
//  (b) the per-category bShouldRender bit
//  (c) the per-category render verbosity cap
//  (d) the legacy PassesCategoryFilter (block-all + allow-list).
//  (e) the optional editor-side per-Owner selection gate (FVisualLogger::ShouldImmediateRenderForOwner).
//
// PREPARE hoists the per-Owner gate and the sink-cache snapshot into one acquisition per *LogfImpl callsite.
// Without it the shape and label macros would each re-check the gate and re-acquire SinksLock.
// Snapshot is skipped when the gate is false so filtered-out shapes cost one atomic load.
#if UE_DEBUG_RENDERING_ENABLED
#define UE_PRIVATE_IMMEDIATE_RENDER_PREPARE() \
	const bool UE_PRIVATE_VLOG_bRenderForOwner = Flags.bRender && FVisualLogger::ShouldImmediateRenderForOwner(Object); \
	const UE::VisualLogger::Private::FImmediateRenderSinkCache::FSinkSnapshot UE_PRIVATE_VLOG_ActiveSinks = \
		UE_PRIVATE_VLOG_bRenderForOwner \
			? UE::VisualLogger::Private::FImmediateRenderSinkCache::Get().CopyActiveSinks() \
			: UE::VisualLogger::Private::FImmediateRenderSinkCache::FSinkSnapshot{};

#define UE_PRIVATE_IMMEDIATE_RENDER(DrawSnippet) \
	if (UE_PRIVATE_VLOG_bRenderForOwner) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_ImmediateRender); \
		for (IVisualLoggerImmediateRenderSink* RenderSink : UE_PRIVATE_VLOG_ActiveSinks) \
		{ \
			RenderSink->DrawSnippet; \
		} \
	}

// Consumes the snapshot PREPARE took; shape and label share one SinksLock acquisition per *LogfImpl.
// SharedBuffer is a TStringBuilder<512> populated once and reused by both COLLAPSED_LOGF_SHARED and this macro to avoid walking varargs twice.
// AnchorExpr and ColorExpr are evaluated lazily inside the gate; each *LogfImpl supplies the formula matching its FVisualLogEntryRenderer replay-side anchor.
// Convex / Mesh / PulledConvex do not invoke this macro - the replay path skips RenderDescription for those shapes so live mirrors that by not calling DrawLabel.
#define UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, AnchorExpr, ColorExpr) \
	if (UE_PRIVATE_VLOG_bRenderForOwner && Flags.bRenderLabel && Fmt != nullptr && Fmt[0] != TEXT('\0') && UE_PRIVATE_VLOG_ActiveSinks.Num() > 0) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_ImmediateRenderLabel); \
		const FStringView LabelView((SharedBuffer).GetData(), (SharedBuffer).Len()); \
		const FVector LabelAnchor = (AnchorExpr); \
		const FColor LabelColor = (ColorExpr); \
		for (IVisualLoggerImmediateRenderSink* RenderSink : UE_PRIVATE_VLOG_ActiveSinks) \
		{ \
			RenderSink->DrawLabel(Object, CategoryName, Verbosity, LabelAnchor, LabelView, LabelColor); \
		} \
	}
#else // UE_DEBUG_RENDERING_ENABLED
// In recording-only builds the render-side locals fold to a constexpr false so BUILD_SHARED_BUFFER's render gate is statically eliminated.
#define UE_PRIVATE_IMMEDIATE_RENDER_PREPARE() \
	constexpr bool UE_PRIVATE_VLOG_bRenderForOwner = false;
#define UE_PRIVATE_IMMEDIATE_RENDER(DrawSnippet)
#define UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, AnchorExpr, ColorExpr)
#endif // UE_DEBUG_RENDERING_ENABLED

// Builds SharedBuffer (TStringBuilder<512>) by walking the *LogfImpl's varargs exactly once, if either the recording or immediate-render path will consume it.
// Both paths gate on Flags.bRecordLabel / Flags.bRenderLabel AND non-empty Fmt; the va_start/AppendV/va_end block is skipped when neither path needs the format.
// Note: the TStringBuilder<512> itself is constructed unconditionally (its constructor is ~5 pointer stores on the *LogfImpl stack frame),
// which is a small cycle delta vs the prior path that deferred construction to inside CollapsedSerializeWithFormattedBuffer.
// Buffer storage is stack-local; pointer / view returned by ToString() / GetData() is valid through the rest of the *LogfImpl scope.
#define UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer) \
	const bool UE_PRIVATE_VLOG_bRecordWantsFormat = Flags.bRecord && Flags.bRecordLabel && Fmt != nullptr && Fmt[0] != TEXT('\0'); \
	const bool UE_PRIVATE_VLOG_bRenderWantsFormat = UE_PRIVATE_VLOG_bRenderForOwner && Flags.bRenderLabel && Fmt != nullptr && Fmt[0] != TEXT('\0'); \
	TStringBuilder<512> SharedBuffer; \
	if (UE_PRIVATE_VLOG_bRecordWantsFormat || UE_PRIVATE_VLOG_bRenderWantsFormat) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_BuildSharedBuffer); \
		va_list SharedArgs; \
		va_start(SharedArgs, Fmt); \
		SharedBuffer.AppendV(Fmt, SharedArgs); \
		va_end(SharedArgs); \
	}

#if UE_DEBUG_RECORDING_ENABLED
// Formats a narrow label and converts it to TCHAR once, so that everything downstream stays TCHAR-only.
static auto FormatUtf8VisualLogV(const UTF8CHAR* Fmt, va_list Args)
{
	constexpr int DefaultBufferSize = 512;
	TUtf8StringBuilder<DefaultBufferSize> Utf8Buffer;
	return WriteToString<DefaultBufferSize>(Utf8Buffer.AppendV(Fmt, Args));
}

// Narrow-format counterpart to COLLAPSED_LOGF, for the text sink. The two label-suppression cases that
// CollapsedLogfV folds into its single Fmt[0] test are tested up front here instead, so that the empty-label
// path skips the conversion as well as the format, and the formatted path can hand the already-converted
// buffer to CollapsedLogfWithBuffer rather than re-walking the varargs through the TCHAR-typed CollapsedLogfV.
// The FVisualLogger:: qualification is needed for the same reason as in COLLAPSED_LOGF above.
#define COLLAPSED_UTF8_LOGF(SerializeSnippet) \
	if (Flags.bRecord) \
	{ \
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_Record); \
		auto SerializeFunc = [&](FVisualLogEntry* CurrentEntry, const TCHAR* Buffer) { SerializeSnippet; }; \
		if (Flags.bRecordLabel && Fmt && Fmt[0] != UTF8CHAR('\0')) \
		{ \
			va_list Args; \
			va_start(Args, Fmt); \
			auto Label = FormatUtf8VisualLogV(Fmt, Args); \
			va_end(Args); \
			FVisualLogger::CollapsedLogfWithBuffer(SerializeFunc, Object, CategoryName, Verbosity, *Label); \
		} \
		else \
		{ \
			FVisualLogger::CollapsedLogfWithBuffer(SerializeFunc, Object, CategoryName, Verbosity, TEXT("")); \
		} \
	}

// Text and histogram have no immediate-render counterpart; only compiled in when recording is enabled.
void FVisualLogger::CategorizedLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const TCHAR* Fmt, ...)
{
	COLLAPSED_LOGF(
		CurrentEntry->AddText(Buffer, CategoryName, Verbosity);
	);
}

void FVisualLogger::Utf8CategorizedLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const UTF8CHAR* Fmt, ...)
{
	COLLAPSED_UTF8_LOGF(
		CurrentEntry->AddText(Buffer, CategoryName, Verbosity);
	);
}
#endif // UE_DEBUG_RECORDING_ENABLED

// Quantize a float Thickness/Mag to the uint16 the recorded format expects.
// Rounding (vs truncating) keeps the recorded path's quantization symmetric: 0.5 cm -> 1 cm rather than 0.5 cm silently dropped to 0.
// Negative inputs are clamped to 0; values above the uint16 ceiling are clamped to MAX_uint16.
static uint16 ThicknessToRecorded(const float ThicknessFloat)
{
	const float Clamped = FMath::Clamp(ThicknessFloat, 0.0f, static_cast<float>(MAX_uint16));
	return static_cast<uint16>(FMath::RoundToInt(Clamped));
}

void FVisualLogger::SegmentLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Start, const FVector& End, const FColor& Color, const float Thickness, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawSegment(Object, CategoryName, Verbosity, Start, End, Color, Thickness));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, (Start + End) * 0.5, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddSegment(Start, End, CategoryName, Verbosity, Color, Buffer, ThicknessToRecorded(Thickness));
	);
}

void FVisualLogger::ArrowLineLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Start, const FVector& End, const FColor& Color, const float Mag, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawArrow(Object, CategoryName, Verbosity, Start, End, Color, Mag));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, (Start + End) * 0.5, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddArrow(Start, End, CategoryName, Verbosity, Color, Buffer, ThicknessToRecorded(Mag));
	);
}

void FVisualLogger::DiscLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Center, const FVector& UpAxis, const float Radius, const FColor& Color, const float Thickness, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawDisc(Object, CategoryName, Verbosity, Center, UpAxis, Radius, Color, Thickness, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Center, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddCircle(Center, UpAxis, Radius, CategoryName, Verbosity, Color, Buffer, ThicknessToRecorded(Thickness), bWireframe);
	);
}

void FVisualLogger::LocationLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Location, float Thickness, const FColor& Color, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawLocation(Object, CategoryName, Verbosity, Location, Thickness, Color));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Location, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddLocation(Location, CategoryName, Verbosity, Color, Buffer, ThicknessToRecorded(Thickness));
	);
}

void FVisualLogger::WorldTextLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Location, const FColor& Color, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Location, Color);
#if UE_DEBUG_RECORDING_ENABLED
	// Unlike shape *LogfImpl bodies, the recording here is gated on bRecord && bRecordLabel: an empty-Description WorldText element carries no payload (the label IS the payload),
	// so suppressing the label suppresses the entry as well rather than spending an FVisualLogShapeElement on a no-op.
	if (Flags.bRecord && Flags.bRecordLabel && Fmt != nullptr && Fmt[0] != TEXT('\0'))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_Record);
		const TCHAR* EffectiveBuffer = SharedBuffer.ToString();
		auto SerializeFunc = [&](FVisualLogEntry* CurrentEntry, const TCHAR* Buffer)
		{
			CurrentEntry->AddWorldText(Location, CategoryName, Verbosity, Color, Buffer);
		};
		FVisualLogger::CollapsedLogfWithBuffer(SerializeFunc, Object, CategoryName, Verbosity, EffectiveBuffer);
	}
#endif // UE_DEBUG_RECORDING_ENABLED
}

void FVisualLogger::SphereLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Center, float Radius, const FColor& Color, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawSphere(Object, CategoryName, Verbosity, Center, Radius, Color, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Center, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddSphere(Center, Radius, CategoryName, Verbosity, Color, Buffer, bWireframe);
	);
}

void FVisualLogger::BoxLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FBox& Box, const FMatrix& Matrix, const FColor& Color, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawBox(Object, CategoryName, Verbosity, Box, Matrix, Color, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	// Anchor matches the FVisualLogEntryRenderer Box case.
	// Matrix is expected to be affine (rotation + translation + uniform/non-uniform scale); FTransform cannot represent shear, so a sheared input matrix produces a wrong anchor.
	// UE_VLOG_OBOX uses an FQuat so this codepath only sees affine matrices in practice.
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, FTransform(Matrix).TransformPosition(Box.GetCenter()), Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddBox(Box, Matrix, CategoryName, Verbosity, Color, Buffer, /*Thickness = */0, bWireframe);
	);
}

void FVisualLogger::ConeLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Origin, const FVector& Direction, const float Length, const float Angle, const FColor& Color, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawCone(Object, CategoryName, Verbosity, Origin, Direction, Length, Angle, Color, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Origin, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddCone(Origin, Direction, Length, Angle, Angle, CategoryName, Verbosity, Color, Buffer, /*Thickness = */0, bWireframe);
	);
}

void FVisualLogger::CylinderLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Start, const FVector& End, const float Radius, const FColor& Color, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawCylinder(Object, CategoryName, Verbosity, Start, End, Radius, Color, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, (Start + End) * 0.5, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddCylinder(Start, End, Radius, CategoryName, Verbosity, Color, Buffer, /*Thickness = */0, bWireframe);
	);
}

void FVisualLogger::CapsuleLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& Base, float HalfHeight, float Radius, const FQuat& Rotation, const FColor& Color, bool bWireframe, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawCapsule(Object, CategoryName, Verbosity, Base, HalfHeight, Radius, Rotation, Color, bWireframe));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	// Anchor matches the FVisualLogEntryRenderer Capsule case.
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, Base + Rotation.RotateVector(FVector(0, 0, HalfHeight)), Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddCapsule(Base, HalfHeight, Radius, Rotation, CategoryName, Verbosity, Color, Buffer, bWireframe);
	);
}

void FVisualLogger::PulledConvexLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const TArray<FVector>& ConvexPoints, float MinZ, float MaxZ, const FColor& Color, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawPulledConvex(Object, CategoryName, Verbosity, ConvexPoints, MinZ, MaxZ, Color));
	COLLAPSED_LOGF(
		CurrentEntry->AddPulledConvex(ConvexPoints, MinZ, MaxZ, CategoryName, Verbosity, Color, Buffer);
	);
}

void FVisualLogger::MeshLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const TArray<FVector>& Vertices, const TArray<int32>& Indices, const FColor& Color, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawMesh(Object, CategoryName, Verbosity, Vertices, Indices, Color));
	COLLAPSED_LOGF(
		CurrentEntry->AddMesh(Vertices, Indices, CategoryName, Verbosity, Color, Buffer);
	);
}

void FVisualLogger::ConvexLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const TArray<FVector>& Points, const FColor& Color, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawConvex(Object, CategoryName, Verbosity, Points, Color));
	COLLAPSED_LOGF(
		CurrentEntry->AddConvexElement(Points, CategoryName, Verbosity, Color, Buffer);
	);
}

#if UE_DEBUG_RECORDING_ENABLED
// Flags.bRecordLabel is intentionally a no-op for histograms: AddHistogramData carries GraphName / DataName but no free-form label string, so the formatted Buffer would have nowhere to land in the entry.
// COLLAPSED_LOGF still expands Buffer for symmetry with the other shape impls; the buffer is simply discarded.
void FVisualLogger::HistogramDataLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, FName GraphName, FName DataName, const FVector2D& Data, const FColor& Color, const TCHAR* Fmt, ...)
{
	COLLAPSED_LOGF(
		CurrentEntry->AddHistogramData(Data, CategoryName, Verbosity, GraphName, DataName);
	);
}
#endif // UE_DEBUG_RECORDING_ENABLED

void FVisualLogger::CoordinateSystemLogfImpl(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, const UE::VisualLogger::FEmitFlags& Flags, const FVector& AxisLoc, const FRotator& AxisRot, const float Scale, const FColor& Color, const float Thickness, const TCHAR* Fmt, ...)
{
	UE_PRIVATE_IMMEDIATE_RENDER_PREPARE();
	UE_PRIVATE_IMMEDIATE_RENDER(DrawCoordinateSystem(Object, CategoryName, Verbosity, AxisLoc, AxisRot, Scale, Color, Thickness));
	UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER(SharedBuffer);
	// Anchor at AxisLoc; the shape's draw helper ignores caller Color (always RGB axes), but the label honors it (mirrors the replay path).
	UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED(SharedBuffer, AxisLoc, Color);
	COLLAPSED_LOGF_SHARED(SharedBuffer,
		CurrentEntry->AddCoordinateSystem(AxisLoc, AxisRot, Scale, CategoryName, Verbosity, Color, Buffer, ThicknessToRecorded(Thickness));
	);
}

#undef COLLAPSED_LOGF
#undef COLLAPSED_LOGF_SHARED
#undef UE_PRIVATE_IMMEDIATE_RENDER
#undef UE_PRIVATE_IMMEDIATE_RENDER_LABEL_SHARED
#undef UE_PRIVATE_IMMEDIATE_RENDER_PREPARE
#undef UE_PRIVATE_VLOG_BUILD_SHARED_BUFFER

// Everything below this point is recording-side state machinery: world resolution, redirects, file output, trace dispatch, navigation data dump, FlushThreadsEntries, etc.
// None of it is reachable from the immediate-render path, so it's gated strictly on UE_DEBUG_RECORDING_ENABLED.
// The matching #endif pairs with the outer (UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED) close.
#if UE_DEBUG_RECORDING_ENABLED

namespace
{
	UWorld* GetWorldForVisualLogger(const UObject* Object)
	{
		UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(Object, EGetWorldErrorMode::ReturnNull) : nullptr;
#if WITH_EDITOR
		if (GIsEditor && World == nullptr)
		{
			// lets use PlayWorld during PIE/Simulate and regular world from editor otherwise, to draw debug information
			IEditorEngineProvider* EditorEngine = GetEditorEngineProvider();
			if (UWorld* EditorPlayWorld = EditorEngine ? EditorEngine->GetEditorPlayWorld() : nullptr)
			{
				World = EditorPlayWorld;
			}
			else if (IEditorWorldProvider* EditorWorldProvider = GetEditorWorldProvider())
			{
				World = EditorWorldProvider->GetEditorWorld();
			}
		}

#endif
		if (!GIsEditor && World == nullptr && GEngine)
		{
			World = GEngine->GetWorld();
		}

		// In last resort we fall back on the global world (i.e., logs produced while world gets GCed)
		if (World == nullptr)
		{
			World = GWorld;
		}

		return World;
	}
}

int32 FVisualLogger::bIsRecording = false;
FVisualLogger::FNavigationDataDump FVisualLogger::NavigationDataDumpDelegate;

#if UE_DEBUG_RECORDING_USING_VLOG
TMap<const UWorld*, FVisualLogger::FOwnerToChildrenRedirectionMap> FVisualLogger::WorldToRedirectionMap;

// Deprecated wrapper kept for one version.
// Forwards through GetEntryToWrite so the filter check is preserved (the old implementation only honored the legacy PassesCategoryFilter and silently skipped per-category state).
PRAGMA_DISABLE_DEPRECATION_WARNINGS
bool FVisualLogger::CheckVisualLogInputInternal(const UObject* Object, const FName& CategoryName, ELogVerbosity::Type Verbosity, UWorld** OutWorld, FVisualLogEntry** OutCurrentEntry)
{
	FVisualLogEntry* Entry = GetEntryToWrite(Object, CategoryName, Verbosity, OutWorld);
	if (OutCurrentEntry)
	{
		*OutCurrentEntry = Entry;
	}
	return Entry != nullptr;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

// Reached only after the caller has confirmed via ResolveAndCheckFilter that the entry should be recorded; intentionally does NOT re-check IsRecording()
// or the legacy block-list / allow-list (PassesCategoryFilter) because ResolveAndCheckFilter has already folded both into Flags.bRecord.
bool FVisualLogger::ResolveWorldAndEntry(const UObject* Object, UWorld** OutWorld, FVisualLogEntry** OutEntry)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_ResolveWorldAndEntry);
	if (!Object || !GEngine || GEngine->bDisableAILogging || Object->HasAnyFlags(RF_ClassDefaultObject))
	{
		return false;
	}

	FVisualLogger& VisualLogger = Get();

	if (OutWorld)
	{
		*OutWorld = GetWorldForVisualLogger(Object);
		if (!ensure(*OutWorld != nullptr))
		{
			return false;
		}
	}

	if (OutEntry)
	{
		*OutEntry = VisualLogger.GetEntryToWrite(Object, VisualLogger.GetTimeStampForObject(Object));
		if (*OutEntry == nullptr)
		{
			return false;
		}
	}

	return true;
}

#else // ^^^ UE_DEBUG_RECORDING_USING_VLOG ^^^ / vvv TRACE ONLY vvv

bool FVisualLogger::CreateEntryInternal(const UObject* Object, FVisualLogEntry& OutEntry, FVisualLogger::FObjectNames& OutNames)
{
	if (IsRecording() == false || !Object || !GEngine || GEngine->bDisableAILogging || Object->HasAnyFlags(RF_ClassDefaultObject))
	{
		return false;
	}

	FVisualLogger& VisualLogger = Get();

	using namespace UE::VisLog::Private;
	FVisualLogEntry NewEntry;
	NewEntry.InitializeEntry(VisualLogger.GetTimeStampForObject(Object));

	// Names are copied inside the lock scopes: an Add on another thread can reallocate ObjectToNamesMap once the lock is released.
	bool bFoundNames = false;
	{
		UE::TReadScopeLock Lock(VisualLogger.RedirectRWLock);
		if (const FObjectNames* Names = VisualLogger.ObjectToNamesMap.Find(Object))
		{
			OutNames = *Names;
			bFoundNames = true;
		}
	}

	if (!bFoundNames)
	{
		UE::TWriteScopeLock Lock(VisualLogger.RedirectRWLock);
		const FObjectNames* Names = VisualLogger.ObjectToNamesMap.Find(Object);
		if (Names == nullptr)
		{
			Names = &VisualLogger.ObjectToNamesMap.Add(Object, VisualLogger.CreateObjectNames(Object));
		}
		OutNames = *Names;
	}

	OutEntry = MoveTemp(NewEntry);

	return true;
}

#endif // UE_DEBUG_RECORDING_USING_VLOG

double FVisualLogger::GetTimeStampForObject(const UObject* Object) const
{
	// Licensees can write their own synchronized clock that can work across the network
	// such an implementation could use the exchanged ServerTime and the relative ClientTime offset.
	if (GetTimeStampFunc)
	{
		return GetTimeStampFunc(Object);
	}

#if WITH_EDITOR
	// When we're in the Editor, use a Global Engine TimeStamp so that we can synchronize between Client and Server instances.
	if (GIsEditor)
	{
		using namespace UE::VisLog::Private;

		double Expected = 0.0;
		EditorOnly::EditorBaseTimeStamp.compare_exchange_strong(Expected, FApp::GetCurrentTime());

		if (EditorOnly::EditorBaseTimeStamp > 0.0)
		{
			return FApp::GetCurrentTime() - EditorOnly::EditorBaseTimeStamp;
		}
	}
#endif // WITH_EDITOR

	// This will be the fallback mode in standalone.  We do not have a synchronized clock.
	const UWorld* WorldForTimeStamp = GetWorldForVisualLogger(Object);

	return WorldForTimeStamp ? WorldForTimeStamp->TimeSeconds : 0.0;
}

void FVisualLogger::SetGetTimeStampFunc(const TFunction<double(const UObject*)> Function)
{
	GetTimeStampFunc = Function;
}

#if UE_DEBUG_RECORDING_USING_VLOG
FVisualLogEntry* FVisualLogger::GetEntryToWrite(const UObject* LogOwner, const FLogCategoryBase& LogCategory, UWorld** OutWorld)
{
	// Seed RecordingMaxVerbosity from the category's runtime verbosity (matches the FLogCategoryBase macro overload of ResolveAndCheckFilter).
	UE::VisualLogger::FEmitFlags Flags;
	if (!ResolveAndCheckFilter(LogCategory, ELogVerbosity::Log, Flags) || !Flags.bRecord)
	{
		return nullptr;
	}

	FVisualLogEntry* LogEntry = nullptr;
	return ResolveWorldAndEntry(LogOwner, OutWorld, &LogEntry) ? LogEntry : nullptr;
}

FVisualLogEntry* FVisualLogger::GetEntryToWrite(const UObject* LogOwner, const FName& CategoryName, ELogVerbosity::Type Verbosity, UWorld** OutWorld)
{
	// FName overload has no FLogCategoryBase to seed RecordingMaxVerbosity from; falls back to ELogVerbosity::All (the ResolveAndCheckFilter default).
	UE::VisualLogger::FEmitFlags Flags;
	if (!ResolveAndCheckFilter(CategoryName, Verbosity, Flags) || !Flags.bRecord)
	{
		return nullptr;
	}

	FVisualLogEntry* LogEntry = nullptr;
	return ResolveWorldAndEntry(LogOwner, OutWorld, &LogEntry) ? LogEntry : nullptr;
}

void FVisualLogger::AddClassToAllowList(UClass& InClass)
{
	ClassAllowList.AddUnique(&InClass);
}

bool FVisualLogger::IsClassAllowed(const UClass& InClass) const
{
	for (const UClass* AllowedRoot : ClassAllowList)
	{
		if (InClass.IsChildOf(AllowedRoot))
		{
			return true;
		}
	}

	return false;
}

void FVisualLogger::AddObjectToAllowList(const UObject& InObject)
{
	UE::TWriteScopeLock Lock(EntryRWLock);
	bool bIsAlreadyInSet = false;
	ObjectAllowList.Add(&InObject, &bIsAlreadyInSet);

	if (!bIsAlreadyInSet)
	{
		{
			UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
			if (FVisualLogEntry* CurrentEntry = CurrentEntryPerObject.Find(&InObject))
			{
				CurrentEntry->SetPassedObjectAllowList(true);
			}
		}

		// We are not locking the thread entry map, we do not expect other threads adding new entries while editing allow list
		UE_MT_SCOPED_READ_ACCESS(ThreadLocalMapListAccessDetector);
		for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
		{
			checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
			UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
			if (FVisualLogEntry* ThreadCurrentEntry = ThreadCurrentEntryMap->Find(&InObject))
			{
				ThreadCurrentEntry->SetPassedObjectAllowList(true);
			}
		}
	}
}

void FVisualLogger::ClearObjectAllowList()
{
	UE::TWriteScopeLock Lock(EntryRWLock);
	for (FObjectKey It : ObjectAllowList)
	{
		{
			UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
			if (FVisualLogEntry* CurrentEntry = CurrentEntryPerObject.Find(It))
			{
				CurrentEntry->SetPassedObjectAllowList(false);
			}
		}

		// We are not locking the thread entry map, we do not expect other threads adding new entries while editing allow list
		UE_MT_SCOPED_READ_ACCESS(ThreadLocalMapListAccessDetector);
		for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
		{
			checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
			UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
			if (FVisualLogEntry* ThreadCurrentEntry = ThreadCurrentEntryMap->Find(It))
			{
				ThreadCurrentEntry->SetPassedObjectAllowList(false);
			}
		}
	}

	ObjectAllowList.Empty();
}

bool FVisualLogger::IsObjectAllowed(const UObject* InObject) const
{
	return ObjectAllowList.Contains(InObject);
}

FVisualLogEntry* FVisualLogger::GetLastEntryForObject(const UObject* Object)
{
	FVisualLogEntry* FoundEntry = nullptr;
	ExecuteOnLastEntryForObject(Object, [&FoundEntry](FVisualLogEntry& LogEntry)
	{
		FoundEntry = &LogEntry;
	});

	return FoundEntry;
}

bool FVisualLogger::ExecuteOnLastEntryForObject(const UObject* Object, TFunctionRef<void(FVisualLogEntry&)> Function)
{
	const UObject* LogOwner = nullptr;
	{
		UE::TReadScopeLock Lock(RedirectRWLock);
		LogOwner = FindRedirectionInternal(Object);
	}

	if (LogOwner != nullptr)
	{
		FVisualLoggerObjectEntryMap& ThreadCurrentEntryMap = GetThreadCurrentEntryMap();
		UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap.EntriesAccessDetector);
		if (FVisualLogEntry* LogEntry = ThreadCurrentEntryMap.Find(LogOwner))
		{
			Function(*LogEntry);
			return true;
		}
	}

	return false;
}

FVisualLogEntry* FVisualLogger::GetEntryToWrite(const UObject* Object, const double TimeStamp, ECreateIfNeeded ShouldCreate)
{
	LLM_SCOPE_BYTAG(VisualLoggerEntry);

	const UObject* LogOwner = nullptr;
	{
		UE::TReadScopeLock Lock(RedirectRWLock);
		LogOwner = FindRedirectionInternal(Object);
	}
	if (LogOwner == nullptr)
	{
		return nullptr;
	}

	FVisualLoggerObjectEntryMap& ThreadCurrentEntryPerObject = GetThreadCurrentEntryMap();
	// Using the Write access since it might flush and reset an entry and/or initialize one.
	UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryPerObject.EntriesAccessDetector);
	FVisualLogEntry* ThreadCurrentEntry = ThreadCurrentEntryPerObject.Find(LogOwner);
	bool bInitializeEntry = false;
	if (ThreadCurrentEntry)
	{
		if (ThreadCurrentEntry->ShouldLog(ShouldCreate))
		{
			if (ThreadCurrentEntry->ShouldFlush(TimeStamp))
			{
				UE::TWriteScopeLock Lock(EntryRWLock);
				UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
				if (FVisualLogEntry* GlobalCurrentEntry = GetEntryToWriteInternal(LogOwner, ThreadCurrentEntry->TimeStamp, ShouldCreate))
				{
					ThreadCurrentEntry->MoveTo(*GlobalCurrentEntry);
				}
			}

			bInitializeEntry = !ThreadCurrentEntry->bIsInitialized;
		}
	}
	else
	{
		// Check to see if it exists in the global map, 
		// if so then force creation for the current thread
		if (ShouldCreate != ECreateIfNeeded::Create)
		{
			UE::TReadScopeLock Lock(EntryRWLock);
			UE_MT_SCOPED_READ_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
			if (CurrentEntryPerObject.Find(LogOwner))
			{
				ShouldCreate = ECreateIfNeeded::Create;
			}
		}

		if (ShouldCreate == ECreateIfNeeded::Create)
		{
			ThreadCurrentEntry = &ThreadCurrentEntryPerObject.Add(LogOwner);

			CalculateEntryAllowLogging(ThreadCurrentEntry, LogOwner, Object);

			bInitializeEntry = ThreadCurrentEntry->bIsAllowedToLog;
		}
	}

	if (bInitializeEntry)
	{
		checkf(ThreadCurrentEntry != nullptr, TEXT("bInitializeEntry can only be true when CurrentEntry is valid."));
		ThreadCurrentEntry->InitializeEntry(TimeStamp);
	}

	if (ThreadCurrentEntry != nullptr && ThreadCurrentEntry->bIsAllowedToLog)
	{
		// Stored open because this path is closed-reachable, and a flag surviving an abort costs one redundant flush.
		AutoRTFM::Open([this]
		{
			bIsFlushRequired.store(true, std::memory_order_relaxed);
		});
	}
	else
	{
		ThreadCurrentEntry = nullptr;
	}

	return ThreadCurrentEntry;
}

FVisualLogEntry* FVisualLogger::GetEntryToWriteInternal(const UObject* Object, const double TimeStamp, const ECreateIfNeeded ShouldCreate)
{
	LLM_SCOPE_BYTAG(VisualLoggerEntry);

	using namespace UE::VisLog::Private;

	// No redirection needed, it should have been done at the time of the thread entry was computed
	const UObject* LogOwner = Object;
	if (LogOwner == nullptr)
	{
		return nullptr;
	}

	// Entry can be created or reused (after being flushed) and will need to be initialized
	bool bInitializeEntry = false;

	// We were previously using UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector) here
	// but Transactionally safe detectors are not reentrant so it is now the responsibility of the caller.
	FVisualLogEntry* CurrentEntry = CurrentEntryPerObject.Find(LogOwner);
	if (CurrentEntry)
	{
		if (CurrentEntry->ShouldLog(ShouldCreate))
		{
			if (CurrentEntry->ShouldFlush(TimeStamp))
			{
				FlushEntry(*CurrentEntry, LogOwner);
			}
	
			bInitializeEntry = !CurrentEntry->bIsInitialized;
		}
	}
	else if (ShouldCreate == ECreateIfNeeded::Create)
	{
		// It's first and only one usage of LogOwner as regular object to get names. We assume once that LogOwner is correct here and only here.
		CurrentEntry = &CurrentEntryPerObject.Add(LogOwner);

		ObjectToNamesMap.Add(LogOwner, CreateObjectNames(LogOwner));
		ObjectToWorldMap.Add(LogOwner, GetWorldForVisualLogger(LogOwner));

		CalculateEntryAllowLogging(CurrentEntry, LogOwner, Object);

		bInitializeEntry = CurrentEntry->bIsAllowedToLog;
	}

	if (bInitializeEntry)
	{
		checkf(CurrentEntry != nullptr, TEXT("bInitializeEntry can only be true when CurrentEntry is valid."));
		CurrentEntry->InitializeEntry(TimeStamp);

		// Let's record the World Time as the local instance sees it.
		if (const TWeakObjectPtr<const UWorld>* WorldWeakPtr = ObjectToWorldMap.Find(LogOwner))
		{
			if (const UWorld* World = WorldWeakPtr->Get())
			{
				CurrentEntry->WorldTimeStamp = World->TimeSeconds;
			}
		}

		if (const AActor* ObjectAsActor = Cast<AActor>(LogOwner))
		{
			CurrentEntry->Location = ObjectAsActor->GetActorLocation();
			CurrentEntry->bIsLocationValid = true;
		}
		else if (const UActorComponent* ObjectAsActorComponent = Cast<UActorComponent>(LogOwner))
		{
			if (const USceneComponent* ObjectAsSceneComponent = Cast<USceneComponent>(ObjectAsActorComponent))
			{
				CurrentEntry->Location = ObjectAsSceneComponent->GetComponentLocation();
				CurrentEntry->bIsLocationValid = true;
			}
			else if (const AActor* ComponentOwner = ObjectAsActorComponent->GetOwner())
			{
				CurrentEntry->Location = ComponentOwner->GetActorLocation();
				CurrentEntry->bIsLocationValid = true;
			}
		}

		// Registering the world in WorldToRedirectionMap is what lets Cleanup(OldWorld) prune its entries.
		const UWorld* RedirectionWorld = GetWorldForRedirectionMap(LogOwner);
		bool bIsWorldRegistered = false;
		{
			UE::TReadScopeLock RedirectReadLock(RedirectRWLock);
			bIsWorldRegistered = WorldToRedirectionMap.Contains(RedirectionWorld);
		}
		if (!bIsWorldRegistered)
		{
			UE::TWriteScopeLock RedirectWriteLock(RedirectRWLock);
			WorldToRedirectionMap.FindOrAdd(RedirectionWorld);
		}

		UE::TReadScopeLock RedirectScopeLock(RedirectRWLock);
		const FOwnerToChildrenRedirectionMap* RedirectionMap = WorldToRedirectionMap.Find(RedirectionWorld);
		if (const IVisualLoggerDebugSnapshotInterface* DebugSnapshotInterface = Cast<const IVisualLoggerDebugSnapshotInterface>(LogOwner))
		{
			DebugSnapshotInterface->GrabDebugSnapshot(CurrentEntry);
		}

		const TArray<TWeakObjectPtr<const UObject>>* Children = RedirectionMap ? RedirectionMap->Find(LogOwner) : nullptr;
		if (Children != nullptr)
		{
			for (const TWeakObjectPtr<const UObject>& Child : *Children)
			{
				if (const IVisualLoggerDebugSnapshotInterface* DebugSnapshotInterface = Cast<const IVisualLoggerDebugSnapshotInterface>(Child.Get()))
				{
					DebugSnapshotInterface->GrabDebugSnapshot(CurrentEntry);
				}
			}
		}
	}

	// No bIsFlushRequired store: GetEntryToWrite arms it for the entry it returns, and Flush serializes every entry it merges here.
	if (CurrentEntry != nullptr && !CurrentEntry->bIsAllowedToLog)
	{
		CurrentEntry = nullptr;
	}

	return CurrentEntry;
}

void FVisualLogger::CalculateEntryAllowLogging(FVisualLogEntry* CurrentEntry, const UObject* LogOwner, const UObject* Object) const
{
	// IsClassAllowed isn't super fast, but this gets calculated only once for every 
	// object trying to log something
	CurrentEntry->bPassedClassAllowList = (ClassAllowList.Num() == 0) || IsClassAllowed(*LogOwner->GetClass()) || IsClassAllowed(*Object->GetClass());
	CurrentEntry->bPassedObjectAllowList = IsObjectAllowed(LogOwner);
	CurrentEntry->UpdateAllowedToLog();
}

void FVisualLogger::FlushThreadsEntries()
{
	UE_MT_SCOPED_READ_ACCESS(ThreadLocalMapListAccessDetector);
	UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
	for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
	{
		checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
		UE_MT_SCOPED_READ_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
		for (auto& ThreadCurrentEntry : *ThreadCurrentEntryMap)
		{
			if (ThreadCurrentEntry.Value.bIsInitialized)
			{
				const UObject* OwnerObject = ThreadCurrentEntry.Key.ResolveObjectPtrEvenIfGarbage();
				if (FVisualLogEntry* GlobalCurrentEntry = GetEntryToWriteInternal(OwnerObject, ThreadCurrentEntry.Value.TimeStamp, ECreateIfNeeded::Create))
				{
					ThreadCurrentEntry.Value.MoveTo(*GlobalCurrentEntry);
				}
			}
		}
	}
}

void FVisualLogger::Flush()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_Flush);
	UE::TWriteScopeLock Lock(EntryRWLock);

	FlushThreadsEntries();

	// Using the Write access since it might flush and reset entries.
	UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
	for (auto& CurrentEntry : CurrentEntryPerObject)
	{
		if (CurrentEntry.Value.bIsInitialized)
		{
			FlushEntry(CurrentEntry.Value, CurrentEntry.Key);
		}
	}
}

void FVisualLogger::FlushEntry(FVisualLogEntry& Entry, const FObjectKey& ObjectKey)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_FlushEntry);
	ensureMsgf(Entry.bIsInitialized, TEXT("FlushEntry should only be called with an initialized entry."));

	const UObject* OwnerObject = ObjectKey.ResolveObjectPtrEvenIfGarbage();

	const FObjectNames& Names = ObjectToNamesMap[ObjectKey];
	for (FVisualLogDevice* Device : OutputDevices)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(VLogPerf_DeviceSerializeCall);
		Device->Serialize(OwnerObject, Names.Name, Names.DisplayName, Names.ClassName, Entry);
	}
	Entry.Reset();
}

thread_local FVisualLogger::FVisualLoggerObjectEntryMap* GThreadCurrentEntryPerObject = nullptr;
FVisualLogger::FVisualLoggerObjectEntryMap& FVisualLogger::GetThreadCurrentEntryMap()
{
	if (GThreadCurrentEntryPerObject == nullptr)
	{
		GThreadCurrentEntryPerObject = new FVisualLoggerObjectEntryMap();
		UE::TWriteScopeLock Lock(EntryRWLock);
		UE_MT_SCOPED_WRITE_ACCESS(ThreadLocalMapListAccessDetector);
		ThreadCurrentEntryMaps.Add(GThreadCurrentEntryPerObject);
	}
	checkf(GThreadCurrentEntryPerObject, TEXT("Unexpected null map entry pointer"));
	return *GThreadCurrentEntryPerObject;
}

void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event1, const FVisualLogEventBase& Event2, const FVisualLogEventBase& Event3, const FVisualLogEventBase& Event4, const FVisualLogEventBase& Event5, const FVisualLogEventBase& Event6)
{
	EventLog(Object, EventTag1, Event1, Event2, Event3, Event4, Event5);
	EventLog(Object, EventTag1, Event6);
}


void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event1, const FVisualLogEventBase& Event2, const FVisualLogEventBase& Event3, const FVisualLogEventBase& Event4, const FVisualLogEventBase& Event5)
{
	EventLog(Object, EventTag1, Event1, Event2, Event3, Event4);
	EventLog(Object, EventTag1, Event5);
}


void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event1, const FVisualLogEventBase& Event2, const FVisualLogEventBase& Event3, const FVisualLogEventBase& Event4)
{
	EventLog(Object, EventTag1, Event1, Event2, Event3);
	EventLog(Object, EventTag1, Event4);
}


void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event1, const FVisualLogEventBase& Event2, const FVisualLogEventBase& Event3)
{
	EventLog(Object, EventTag1, Event1, Event2);
	EventLog(Object, EventTag1, Event3);
}


void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event1, const FVisualLogEventBase& Event2)
{
	EventLog(Object, EventTag1, Event1);
	EventLog(Object, EventTag1, Event2);
}


void FVisualLogger::EventLog(const UObject* LogOwner, const FVisualLogEventBase& Event1, const FName EventTag1, const FName EventTag2, const FName EventTag3, const FName EventTag4, const FName EventTag5, const FName EventTag6)
{
	EventLog(LogOwner, EventTag1, Event1, EventTag2, EventTag3, EventTag4, EventTag5, EventTag6);
}


void FVisualLogger::EventLog(const UObject* Object, const FName EventTag1, const FVisualLogEventBase& Event, const FName EventTag2, const FName EventTag3, const FName EventTag4, const FName EventTag5, const FName EventTag6)
{
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);
	const FName CategoryName(*Event.Name);

	// Route through ResolveAndCheckFilter so EventLog honors per-category bShouldRecord, RecordingMaxVerbosity, and the legacy block-list - matching the macro path.
	// The UE_VLOG_EVENT* macros only gate on IsRecording(), so without this check the per-category filter would be bypassed.
	UE::VisualLogger::FEmitFlags Flags;
	if (!ResolveAndCheckFilter(CategoryName, ELogVerbosity::Log, Flags) || !Flags.bRecord)
	{
		return;
	}

	UWorld* World = nullptr;
	FVisualLogEntry* CurrentEntry = nullptr;
	if (ResolveWorldAndEntry(Object, &World, &CurrentEntry) == false)
	{
		return;
	}

	int32 Index = CurrentEntry->Events.Find(FVisualLogEvent(Event));
	if (Index != INDEX_NONE)
	{
		CurrentEntry->Events[Index].Counter++;
	}
	else
	{
		Index = CurrentEntry->AddEvent(Event);
	}

	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag1)++;
	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag2)++;
	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag3)++;
	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag4)++;
	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag5)++;
	CurrentEntry->Events[Index].EventTags.FindOrAdd(EventTag6)++;
	CurrentEntry->Events[Index].EventTags.Remove(NAME_None);
}

void FVisualLogger::NavigationDataDump(const UObject* Object, const FLogCategoryBase& Category, const ELogVerbosity::Type Verbosity, const FBox& Box)
{
	NavigationDataDump(Object, Category.GetCategoryName(), Verbosity, Box);
}

void FVisualLogger::NavigationDataDump(const UObject* Object, const FName& CategoryName, const ELogVerbosity::Type Verbosity, const FBox& Box)
{
	SCOPE_CYCLE_COUNTER(STAT_VisualLog);

	// Filter first, then resolve world + entry. Same rationale as EventLog above.
	UE::VisualLogger::FEmitFlags Flags;
	if (!ResolveAndCheckFilter(CategoryName, Verbosity, Flags) || !Flags.bRecord)
	{
		return;
	}

	UWorld* World = nullptr;
	FVisualLogEntry* CurrentEntry = nullptr;
	if (ResolveWorldAndEntry(Object, &World, &CurrentEntry) == false || CurrentEntry == nullptr)
	{
		return;
	}

	NavigationDataDumpDelegate.Broadcast(Object, CategoryName, Verbosity, Box, *World, *CurrentEntry);
}
#endif // UE_DEBUG_RECORDING_USING_VLOG

FVisualLogger& FVisualLogger::Get()
{
	static FVisualLogger GVisLog;
	return GVisLog;
}

FVisualLogger::FVisualLogger()
{
	bForceUniqueLogNames = true;

	if (FParse::Param(FCommandLine::Get(), TEXT("EnableVisualLoggerTrace")))
	{
		SetIsRecordingToTrace(true);
	}
	else
	{
		bIsRecordingToTrace = false;
	}

#if UE_DEBUG_RECORDING_USING_VLOG
	bIsRecordingToFile = false;

	BlockAllCategories(false);
	AddDevice(&FVisualLoggerBinaryFileDevice::Get());
	SetIsRecording(GEngine ? !!GEngine->bEnableVisualLogRecordingOnStart : false);
	SetIsRecordingOnServer(false);

	if (FParse::Param(FCommandLine::Get(), TEXT("EnableAILogging")))
	{
		SetIsRecording(true);
		SetIsRecordingToFile(true);
	}

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("VisualLogger"), 0.0f, [this](const float DeltaTime)
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_FVisualLogger_Tick);

		Tick(DeltaTime);

		return true;
	});

#if WITH_EDITOR
	PIEStartedHandle = UE::Editor::PIE::OnStart.AddLambda([this](bool bSimulating)
		{
			// Don't reset if we're not going to PIE in the same process
			if (!GetEditorEngineProvider()->IsPlaySessionDestinationInProcess())
			{
				return;
			}

			// We only want to do this if we are using unique log names, otherwise it makes more sense
			// to just continue logging at later timestamps on the same timeline as the previous one.
			if (bForceUniqueLogNames)
			{
				int32 OldUniqueNumber = UE::VisLog::Private::UniqueRunNumber;
				OnDataReset();
				UE::VisLog::Private::UniqueRunNumber = OldUniqueNumber + 1;
			}
		});
#endif // WITH_EDITOR
#endif // UE_DEBUG_RECORDING_USING_VLOG
}

void FVisualLogger::SetIsRecording(const bool bInIsRecording)
{
#if UE_DEBUG_RECORDING_USING_VLOG
	if (bInIsRecording == false && bInIsRecording != !!bIsRecording && FParse::Param(FCommandLine::Get(), TEXT("LogNavOctree")))
	{
		NavigationDataDump(GetWorldForVisualLogger(nullptr), LogNavigation, ELogVerbosity::Log, FBox());
	}

	if (IsRecordingToFile())
	{
		SetIsRecordingToFile(false);
	}
#endif // UE_DEBUG_RECORDING_USING_VLOG

	const bool bWasRecording = !!bIsRecording;
	bIsRecording = bInIsRecording;
	if (bWasRecording != bInIsRecording)
	{
		OnRecordingStateChanged.Broadcast(bInIsRecording);
	}
};

void FVisualLogger::SetIsRecordingToTrace(const bool bInIsRecording)
{
	if (!bIsRecording && bInIsRecording)
	{
		SetIsRecording(true);
	}

	FVisualLoggerTraceDevice& Device = FVisualLoggerTraceDevice::Get();
	if (bIsRecordingToTrace && !bInIsRecording)
	{
		Device.StopRecordingToFile(0.0);
#if UE_DEBUG_RECORDING_USING_VLOG
		RemoveDevice(&Device);
#endif
	}
	else if (!bIsRecordingToTrace && bInIsRecording)
	{
		Device.StartRecordingToFile(0.0);
#if UE_DEBUG_RECORDING_USING_VLOG
		AddDevice(&Device);
#endif
	}

	bIsRecordingToTrace = bInIsRecording;
}

void FVisualLogger::SetUseUniqueNames(const bool bEnable)
{
	bForceUniqueLogNames = bEnable;
	UE::VisLog::Private::UniqueLogPrefix.Empty();
}

void FVisualLogger::Redirect(const UObject* FromObject, const UObject* ToObject)
{
	FVisualLogger& Logger = Get();
	UObject* NewRedirection = nullptr;
	{
		UE::TWriteScopeLock Lock(Logger.RedirectRWLock);
		NewRedirection = Logger.RedirectInternal(FromObject, ToObject);
	}
	UE_CVLOG(FromObject != nullptr && NewRedirection != nullptr, FromObject, LogVisual, Log, TEXT("Redirected '%s' to '%s'"), *FromObject->GetName(), *NewRedirection->GetName());
}

UObject* FVisualLogger::RedirectInternal(const UObject* FromObject, const UObject* ToObject)
{
	if (FromObject == ToObject || FromObject == nullptr || ToObject == nullptr)
	{
		return nullptr;
	}

	const TWeakObjectPtr<const UObject> FromWeakPtr(FromObject);

	TWeakObjectPtr<const UObject>& WeakOwnerEntry = ChildToOwnerMap.FindOrAdd(FromObject);

#if UE_DEBUG_RECORDING_USING_VLOG
	const UObject* DirectOwner = WeakOwnerEntry.Get();
	const UObject* NewDirectOwner = ToObject;
	if (DirectOwner != ToObject)
	{
		FOwnerToChildrenRedirectionMap& OwnerToChildrenMap = GetRedirectionMap(FromObject);
		const TArray<TWeakObjectPtr<const UObject>>* ObjectChildren = OwnerToChildrenMap.Find(FromObject);

		// A valid direct owner indicates that FromObject was in one or many list(s)
		// of children so remove it and its children from the owner hierarchy
		if (DirectOwner != nullptr)
		{
			const UObject* Owner = DirectOwner;
			while (Owner != nullptr)
			{
				if (TArray<TWeakObjectPtr<const UObject>>* DirectOwnerChildren = OwnerToChildrenMap.Find(Owner))
				{
					DirectOwnerChildren->RemoveSingleSwap(FromWeakPtr);
					if (ObjectChildren != nullptr)
					{
						for (const TWeakObjectPtr<const UObject>& Child : *ObjectChildren)
						{
							DirectOwnerChildren->RemoveSingleSwap(Child);
						}
					}
				}

				const TWeakObjectPtr<const UObject>* WeakOwner = ChildToOwnerMap.Find(Owner);
				Owner = WeakOwner ? WeakOwner->Get() : nullptr;
			}
		}

		// Add this child with its children (if any) to the owner hierarchy
		const UObject* Owner = NewDirectOwner;
		while (Owner != nullptr)
		{
			TArray<TWeakObjectPtr<const UObject>>* OwnerChildren = OwnerToChildrenMap.Find(Owner);
			if (OwnerChildren == nullptr)
			{
				// Entry not found, add it and refresh current object children since it might have been reallocated
				OwnerChildren = &OwnerToChildrenMap.Emplace(Owner);
				ObjectChildren = ObjectChildren ? OwnerToChildrenMap.Find(FromObject) : nullptr;
			}

			check(OwnerChildren);
			OwnerChildren->Add(FromWeakPtr);
			if (ObjectChildren != nullptr)
			{
				OwnerChildren->Append(*ObjectChildren);
			}

			const TWeakObjectPtr<const UObject>* WeakOwner = ChildToOwnerMap.Find(Owner);
			Owner = WeakOwner ? WeakOwner->Get() : nullptr;
		}
	}
#endif // UE_DEBUG_RECORDING_USING_VLOG

	WeakOwnerEntry = ToObject;

	UObject* NewRedirection = FindRedirectionInternal(ToObject);
	return NewRedirection;
}

UObject* FVisualLogger::FindRedirectionInternal(const UObject* Object) const
{
	// Validate the input by round-tripping through a weak pointer; this matches the previous behavior
	// of returning nullptr when the caller passed a stale UObject pointer (e.g. an object whose slot
	// in GUObjectArray has been invalidated). Call sites such as GetEntryToWrite rely on this contract
	// and use the returned pointer as a TMap key, where a dangling result would produce stale entries.
	const FWeakObjectPtr WeakObject(Object);
	UObject* const ResolvedObject = WeakObject.Get(/*bEvenIfPendingKill*/true);
	if (ResolvedObject == nullptr)
	{
		return nullptr;
	}

	// Fast path: most objects are not redirected. Skip directly to the first map lookup and short-circuit
	// the loop when it misses, avoiding the per-iteration TWeakObjectPtr assignment that the previous
	// implementation paid even for non-redirected objects.
	const TWeakObjectPtr<const UObject>* Parent = ChildToOwnerMap.Find(ResolvedObject);
	if (Parent == nullptr)
	{
		return ResolvedObject;
	}

	const UObject* Current = ResolvedObject;
	// Defensive cap on chain depth. Redirect() stores the immediate ToObject without resolving it, so a caller
	// that registers Redirect(A, A) or Redirect(A, B) followed by Redirect(B, A) creates a cycle that would
	// otherwise spin here forever (this was equally true before this CL). MaxRedirectHops should be far above
	// any realistic chain depth; hitting it indicates a malformed redirect graph.
	constexpr int32 MaxRedirectHops = 64;
	for (int32 Hop = 0; Hop < MaxRedirectHops; ++Hop)
	{
		// An intermediate redirect that no longer points to a live object stops traversal and we return the
		// last good owner. Note IsValid() defaults to bEvenIfPendingKill=false, so pending-kill targets stop too.
		if (!Parent->IsValid())
		{
			// This path is closed-reachable and a bare atomic store is an AutoRTFM hazard; a flag surviving an abort just costs one redundant cleanup.
			AutoRTFM::Open([this]
			{
				bContainsInvalidRedirects.store(true, std::memory_order_relaxed);
			});
			return const_cast<UObject*>(Current);
		}

		const UObject* const Next = Parent->Get(/*bEvenIfPendingKill*/true);
		const TWeakObjectPtr<const UObject>* NextParent = ChildToOwnerMap.Find(Next);
		if (NextParent == nullptr)
		{
			return const_cast<UObject*>(Next);
		}

		Current = Next;
		Parent = NextParent;
	}

	UE_LOGF(LogVisual, Warning, "FindRedirectionInternal aborted after %d hops, suspected cycle in ChildToOwnerMap starting from %ls.",
		MaxRedirectHops, *GetNameSafe(ResolvedObject));
	AutoRTFM::Open([this]
	{
		bContainsInvalidRedirects.store(true, std::memory_order_relaxed);
	});
	return const_cast<UObject*>(Current);
}

FVisualLogger::FObjectNames FVisualLogger::CreateObjectNames(TNotNull<const UObject*> LogOwner)
{
	if (bForceUniqueLogNames && UE::VisLog::Private::UniqueLogPrefix.IsEmpty())
	{
		UE::VisLog::Private::UniqueLogPrefix = FString::Printf(TEXT("[%d] "), UE::VisLog::Private::UniqueRunNumber);
	}

	const UWorld* World = GetWorldForVisualLogger(LogOwner);
	const bool bIsStandalone = (World == nullptr || World->GetNetMode() == NM_Standalone);

	// We use the fully qualified name in order to minimize the chance of name conflict. Otherwise, we end up losing or merging several log entries
	//  because they share the same object name (e.g. if the LogOwner is a given primitive component, then its name will likely be "PrimitiveComponent", which 
	//  means that if 2 log entries are added at the same frame for 2 different primitive components, only one will remain, because the OwnerName is the stored key, not the object...)
	const FName LogName(*FString::Printf(TEXT("%s%s%s"),
		*UE::VisLog::Private::UniqueLogPrefix,
		bIsStandalone ? TEXT("") : *FString::Printf(TEXT("(%s) "), *GetDebugStringForWorld(World)),
		*LogOwner->GetFullName()));

	const FName LogDisplayName(*FString::Printf(TEXT("%s%s%s%s"),
		*UE::VisLog::Private::UniqueLogPrefix,
		bIsStandalone ? TEXT("") : *FString::Printf(TEXT("(%s) "), *GetDebugStringForWorld(World)),
		*LogOwner->GetName(),
		bForceUniqueLogNames ? *FString::Printf(TEXT(" [%d]"), LogOwner->GetUniqueID()) : TEXT("")));

	return {.Name = LogName, .DisplayName = LogDisplayName, .ClassName = LogOwner->GetClass()->GetFName()};
}

void FVisualLogger::Tick(float DeltaTime)
{
#if UE_DEBUG_RECORDING_USING_VLOG
	// Clear before flushing so an entry logged while Flush runs re-arms the flag instead of being wiped.
	if (bIsFlushRequired.exchange(false, std::memory_order_relaxed))
	{
		Flush();
	}
#endif //UE_DEBUG_RECORDING_USING_VLOG

	// Clear before cleaning so an invalid redirect discovered while CleanupRedirects waits on the write lock re-arms the flag instead of being wiped.
	if (bContainsInvalidRedirects.exchange(false, std::memory_order_relaxed))
	{
		CleanupRedirects();
	}
}

void FVisualLogger::CleanupRedirects()
{
	UE::TWriteScopeLock Lock(RedirectRWLock);
	for (auto It = ChildToOwnerMap.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

#if UE_DEBUG_RECORDING_USING_VLOG

void FVisualLogger::TearDown()
{
#if WITH_EDITOR
	UE::Editor::PIE::OnStart.Remove(PIEStartedHandle);
#endif

	SetIsRecording(false);
	SetIsRecordingToFile(false);
	RemoveDevice(&FVisualLoggerBinaryFileDevice::Get());
}

void FVisualLogger::OnDataReset()
{
	using namespace UE::VisLog::Private;

	UniqueRunNumber = 0;
	UniqueLogPrefix.Empty();

#if WITH_EDITOR
	IEditorWorldProvider* EditorWorldProvider = GIsEditor ? GetEditorWorldProvider() : nullptr;
	if (EditorWorldProvider)
	{
		const UWorld* EditorWorld = EditorWorldProvider->GetEditorWorld();
		if (EditorWorld)
		{
			// Reset the base timestamp to zero so the next (aka first) log entry will set this variable to determine the global offset in GetTimeStampForObject
			// This ensures that when you start recording, the first entry appears to be at 0.0 (computed as TimeStamp - EditorBaseTimeStamp)
			EditorOnly::EditorBaseTimeStamp = 0.0;
		}
	}
#endif
}

UObject* FVisualLogger::FindRedirection(const UObject* Object)
{
	FVisualLogger& Logger = Get();
	UE::TReadScopeLock Lock(Logger.RedirectRWLock);
	return Logger.FindRedirectionInternal(Object);
}

bool FVisualLogger::FindObjectNames(const UObject* Object, FObjectNames& OutNames) const
{
	if (Object == nullptr)
	{
		return false;
	}

	const UObject* LogOwner = nullptr;
	{
		UE::TReadScopeLock Lock(RedirectRWLock);
		LogOwner = FindRedirectionInternal(Object);
	}
	if (LogOwner == nullptr)
	{
		return false;
	}

	UE::TReadScopeLock Lock(EntryRWLock);
	if (const FObjectNames* Names = ObjectToNamesMap.Find(LogOwner))
	{
		OutNames = *Names;
		return true;
	}
	return false;
}

void FVisualLogger::Cleanup(UWorld* OldWorld, const bool bReleaseMemory)
{
	const bool WasRecordingToFile = IsRecordingToFile();
	if (WasRecordingToFile)
	{
		SetIsRecordingToFile(false);
	}

	Flush();
	for (FVisualLogDevice* Device : Get().OutputDevices)
	{
		Device->Cleanup(bReleaseMemory);
	}

	if (OldWorld != nullptr)
	{
		// perform cleanup only if provided world is valid and was registered
		if (WorldToRedirectionMap.Remove(OldWorld))
		{
			if (WorldToRedirectionMap.Num() == 0)
			{
				WorldToRedirectionMap.Reset();
				ObjectToWorldMap.Reset();
				ChildToOwnerMap.Reset();

				UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
				CurrentEntryPerObject.Reset();

				for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
				{
					checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
					UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
					ThreadCurrentEntryMap->Reset();
				}
				ObjectToNamesMap.Reset();
			}
			else
			{
				UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
				for (auto It = ObjectToWorldMap.CreateIterator(); It; ++It)
				{
					if (It.Value() == OldWorld)
					{
						FObjectKey Obj = It.Key();
						It.RemoveCurrent();
						CurrentEntryPerObject.Remove(Obj);

						for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
						{
							checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
							UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
							ThreadCurrentEntryMap->Remove(Obj);
						}
						ObjectToNamesMap.Remove(Obj);
					}
				}

				for (FChildToOwnerRedirectionMap::TIterator It = ChildToOwnerMap.CreateIterator(); It; ++It)
				{
					UObject* Object = It->Key.ResolveObjectPtrEvenIfGarbage();
					if (Object == nullptr || Object->GetWorld() == OldWorld)
					{
						It.RemoveCurrent();
					}
				}
			}
		}
	}
	else
	{
		WorldToRedirectionMap.Reset();
		ObjectToWorldMap.Reset();
		ChildToOwnerMap.Reset();

		UE_MT_SCOPED_WRITE_ACCESS(CurrentEntryPerObject.EntriesAccessDetector);
		CurrentEntryPerObject.Reset();

		for (FVisualLoggerObjectEntryMap* ThreadCurrentEntryMap : ThreadCurrentEntryMaps)
		{
			checkf(ThreadCurrentEntryMap, TEXT("Unexpected null map entry pointer"));
			UE_MT_SCOPED_WRITE_ACCESS(ThreadCurrentEntryMap->EntriesAccessDetector);
			ThreadCurrentEntryMap->Reset();
		}
		ObjectToNamesMap.Reset();
	}

	{
		UE::TWriteScopeLock Lock(LastUniqueIdsLock);
		LastUniqueIds.Reset();
	}

	if (WasRecordingToFile)
	{
		SetIsRecordingToFile(true);
	}
}

int32 FVisualLogger::GetUniqueId(const double Timestamp)
{
	UE::TWriteScopeLock Lock(LastUniqueIdsLock);
	return LastUniqueIds.FindOrAdd(Timestamp)++;
}

const UWorld* FVisualLogger::GetWorldForRedirectionMap(const UObject* InObject)
{
	const UWorld* World = nullptr;
	if (const TWeakObjectPtr<const UWorld>* Entry = Get().ObjectToWorldMap.Find(InObject))
	{
		World = Entry->Get();
	}

	if (World == nullptr)
	{
		World = GetWorldForVisualLogger(InObject);
	}

	return World;
}

FVisualLogger::FOwnerToChildrenRedirectionMap& FVisualLogger::GetRedirectionMap(const UObject* InObject)
{
	return WorldToRedirectionMap.FindOrAdd(GetWorldForRedirectionMap(InObject));
}

void FVisualLogger::SetIsRecordingToFile(const bool InIsRecording)
{
	if (!bIsRecording && InIsRecording)
	{
		SetIsRecording(true);
	}

	UWorld* World = GEngine ? GEngine->GetWorld() : nullptr;

	const FString BaseFileName = LogFileNameGetter.IsBound() ? LogFileNameGetter.Execute() : TEXT("VisualLog");
	const FString MapName = World ? World->GetMapName() : TEXT("");

	const FString OutputFileName = FString::Printf(TEXT("%s_%s"), *BaseFileName, *MapName);

	if (bIsRecordingToFile && !InIsRecording)
	{
		for (FVisualLogDevice* Device : OutputDevices)
		{
			// the trace device's stop turns the trace channel off, which only SetIsRecordingToTrace may do
			if (Device->HasFlags(EVisualLoggerDeviceFlags::CanSaveToFile) && Device != &FVisualLoggerTraceDevice::Get())
			{
				Device->SetFileName(OutputFileName);
				Device->StopRecordingToFile(World ? World->TimeSeconds : StartRecordingToFileTime);
			}
		}
	}
	else if (!bIsRecordingToFile && InIsRecording)
	{
		StartRecordingToFileTime = World ? World->TimeSeconds : 0;
		for (FVisualLogDevice* Device : OutputDevices)
		{
			if (Device->HasFlags(EVisualLoggerDeviceFlags::CanSaveToFile))
			{
				Device->StartRecordingToFile(StartRecordingToFileTime);
			}
		}
	}

	bIsRecordingToFile = InIsRecording;
}

void FVisualLogger::DiscardRecordingToFile()
{
	if (bIsRecordingToFile)
	{
		for (FVisualLogDevice* Device : OutputDevices)
		{
			// skipped for the same reason as in SetIsRecordingToFile
			if (Device->HasFlags(EVisualLoggerDeviceFlags::CanSaveToFile) && Device != &FVisualLoggerTraceDevice::Get())
			{
				Device->DiscardRecordingToFile();
			}
		}

		bIsRecordingToFile = false;
	}
}

bool FVisualLogger::IsCategoryLogged(const FLogCategoryBase& Category) const
{
	if ((GEngine && GEngine->bDisableAILogging) || IsRecording() == false)
	{
		return false;
	}

	return PassesCategoryFilter(Category.GetCategoryName());
}

#endif // UE_DEBUG_RECORDING_USING_VLOG

const FGuid EVisualLoggerVersion::GUID = FGuid(0xA4237A36, 0xCAEA41C9, 0x8FA218F8, 0x58681BF3);
FCustomVersionRegistration GVisualLoggerVersion(EVisualLoggerVersion::GUID, EVisualLoggerVersion::LatestVersion, TEXT("VisualLogger"));

#if UE_DEBUG_RECORDING_USING_VLOG

class FLogVisualizerExec : private FSelfRegisteringExec
{
protected:
	/** Console commands, see embedded usage statement **/
	virtual bool Exec_Dev(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
	{
		if (FParse::Command(&Cmd, TEXT("VISLOG")))
		{
			const FString Command = FParse::Token(Cmd, /*UseEscape*/ false);
			if (Command == TEXT("record"))
			{
				if (GIsEditor)
				{
					FVisualLogger::Get().SetIsRecording(true);
				}
				else
				{
					FVisualLogger::Get().SetIsRecordingToFile(true);
				}
				return true;
			}
			else if (Command == TEXT("stop"))
			{
				if (GIsEditor)
				{
					FVisualLogger::Get().SetIsRecording(false);
				}
				else
				{
					FVisualLogger::Get().SetIsRecordingToFile(false);
				}
				return true;
			}
			else if (Command == TEXT("disableallbut"))
			{
				const FString Category = FParse::Token(Cmd, /*UseEscape*/ true);
				FVisualLogger::Get().BlockAllCategories(true);
				FVisualLogger::Get().AddCategoryToAllowList(*Category);
				return true;
			}
			else if (Command.IsEmpty() && FModuleManager::Get().LoadModulePtr<IModuleInterface>("LogVisualizer"))
			{
				FGlobalTabmanager::Get()->TryInvokeTab(FName("VisualLogger"));
				return true;
			}
		}
		else if (FParse::Command(&Cmd, TEXT("LogNavOctree")))
		{
			FVisualLogger::NavigationDataDump(GetWorldForVisualLogger(InWorld), LogNavigation, ELogVerbosity::Log, FBox());
		}

		return false;
	}
} LogVisualizerExec;

#endif // UE_DEBUG_RECORDING_USING_VLOG

#endif // UE_DEBUG_RECORDING_ENABLED

#endif // (UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED)
