// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	D3D12Residency.h: D3D memory residency functions.
=============================================================================*/

#pragma once

#include "D3D12RHI.h" // For ENABLE_RESIDENCY_MANAGEMENT

#if !defined(D3D12_PLATFORM_NEEDS_RESIDENCY_MANAGEMENT)
	#define D3D12_PLATFORM_NEEDS_RESIDENCY_MANAGEMENT 1
#endif

#if !(D3D12_PLATFORM_NEEDS_RESIDENCY_MANAGEMENT)
static_assert(ENABLE_RESIDENCY_MANAGEMENT == 0, "This platform doesn't need memory residency management. Please disable it.");
namespace D3DX12Residency
{
	class ManagedObject {};
	class ResidencySet {};
	class ResidencyManager {};

	class IDXGIAdapter3;
}
#else
#include "D3D12Util.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/AllowWindowsPlatformAtomics.h"

THIRD_PARTY_INCLUDES_START
#pragma warning(push)
#pragma warning(disable: 6031)
	#include <D3DX12Residency.h>
#pragma warning(pop)
THIRD_PARTY_INCLUDES_END

#include "Windows/HideWindowsPlatformAtomics.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if ENABLE_RESIDENCY_MANAGEMENT
#include "Async/RecursiveMutex.h"
#include "D3D12Queue.h"
#include "RHIResidency.h"

// D3D12.ResidencyManagement, fixed at device creation.
enum class ED3D12ResidencyMode : uint8
{
	Off,
	Legacy,		// D3DX12Residency library.
	Tracker,	// RHICore residency tracker.
};

extern ED3D12ResidencyMode GD3D12ResidencyMode;
extern bool GD3D12StartResourceResident;
extern int32 GD3D12ResidencyDebugBudgetMB;

inline bool D3D12UseLegacyResidency() { return GD3D12ResidencyMode == ED3D12ResidencyMode::Legacy; }
inline bool D3D12UseResidencyTracker() { return GD3D12ResidencyMode == ED3D12ResidencyMode::Tracker; }
#else // ENABLE_RESIDENCY_MANAGEMENT
inline constexpr bool D3D12UseLegacyResidency() { return false; }
inline constexpr bool D3D12UseResidencyTracker() { return false; }
#endif // ENABLE_RESIDENCY_MANAGEMENT

struct FD3D12ResidencyHandle : public D3DX12Residency::ManagedObject
{
#if DO_CHECK
	class FD3D12GPUObject* GPUObject = nullptr;
#endif
#if ENABLE_RESIDENCY_MANAGEMENT
	UE::RHICore::Residency::FPageableId PageableId = UE::RHICore::Residency::InvalidPageableId; // Tracker mode only.
#endif // ENABLE_RESIDENCY_MANAGEMENT
};

namespace D3DX12Residency
{
#if ENABLE_RESIDENCY_MANAGEMENT
	inline void Initialize(FD3D12ResidencyHandle& Object, ID3D12Pageable* pResource, uint64 ObjectSize, class FD3D12GPUObject* GPUObject)
	{
		if (D3D12UseLegacyResidency())
		{
#if DO_CHECK
			Object.GPUObject = GPUObject;
#endif
			Object.Initialize(pResource, ObjectSize, 0, GD3D12StartResourceResident ? ManagedObject::RESIDENCY_STATUS::RESIDENT : ManagedObject::RESIDENCY_STATUS::EVICTED);
		}
	}
#endif

	inline bool IsInitialized(FD3D12ResidencyHandle& Object)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		return D3D12UseLegacyResidency() && Object.IsInitialized();
#else
		return false;
#endif
	}

	inline bool IsInitialized(FD3D12ResidencyHandle* pObject)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		return D3D12UseLegacyResidency() && pObject && IsInitialized(*pObject);
#else
		return false;
#endif
	}

	inline void BeginTrackingObject(ResidencyManager& ResidencyManager, FD3D12ResidencyHandle& Object)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			ResidencyManager.BeginTrackingObject(&Object);
		}
#endif
	}

	inline void EndTrackingObject(ResidencyManager& ResidencyManager, FD3D12ResidencyHandle& Object)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			ResidencyManager.EndTrackingObject(&Object);
		}
#endif
	}

#if ENABLE_RESIDENCY_MANAGEMENT
	inline void InitializeResidencyManager(ResidencyManager& ResidencyManager, ID3D12Device* Device, uint32 GPUIndex, IDXGIAdapter3* Adapter, uint32 MaxLatency)
	{
		if (D3D12UseLegacyResidency())
		{
			ResidencyManager.SetStartEvicted(!GD3D12StartResourceResident);
			VERIFYD3D12RESULT(ResidencyManager.Initialize(Device, GPUIndex, Adapter, MaxLatency));
		}
	}
#endif

	inline void DestroyResidencyManager(ResidencyManager& ResidencyManager)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			ResidencyManager.Destroy();
		}
#endif
	}

	inline ResidencySet* CreateResidencySet(ResidencyManager& ResidencyManager)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		return D3D12UseLegacyResidency() ? ResidencyManager.CreateResidencySet() : nullptr;
#else
		return nullptr;
#endif
	}

	inline void DestroyResidencySet(ResidencyManager& ResidencyManager, ResidencySet* pSet)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency() && pSet)
		{
			ResidencyManager.DestroyResidencySet(pSet);
		}
#endif
	}

	inline void Open(ResidencySet* pSet)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency() && pSet)
		{
			const HRESULT hr = pSet->Open();
			if (FAILED(hr))
			{
				FString Message;
				if (hr == E_FAIL)
				{
					Message = TEXT("No command list slot was available. Too many residency sets are open concurrently. \
								    Consider raising MAX_NUM_CONCURRENT_CMD_LISTS in d3dx12residency.h");
				}
				VerifyD3D12Result(hr, "pSet->Open()", __FILE__, __LINE__, nullptr, Message);
			}
		}
#endif
	}

	inline void Close(ResidencySet* pSet)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency() && pSet)
		{
			VERIFYD3D12RESULT(pSet->Close());
		}
#endif
	}

	inline void Insert(ResidencySet& Set, FD3D12ResidencyHandle& Object)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			check(Object.IsInitialized());
			Set.Insert(&Object);
		}
#endif
	}

	inline void InsertAfterClose(ResidencySet& Set, FD3D12ResidencyHandle& Object)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			check(Object.IsInitialized());
			if (!Set.InsertAfterClose(&Object))
			{
				VERIFYD3D12RESULT(E_OUTOFMEMORY);
			}
		}
#endif
	}

	inline void Insert(ResidencySet& Set, FD3D12ResidencyHandle* pObject)
	{
#if ENABLE_RESIDENCY_MANAGEMENT
		if (D3D12UseLegacyResidency())
		{
			check(pObject && pObject->IsInitialized());
			Set.Insert(pObject);
		}
#endif
	}
}

typedef D3DX12Residency::ResidencySet FD3D12ResidencySet;
typedef D3DX12Residency::ResidencyManager FD3D12ResidencyManager;

#if ENABLE_RESIDENCY_MANAGEMENT
class FD3D12CommandList;
class FD3D12Device;
class FD3D12Queue;

// D3D12 backend of the RHICore residency tracker. Inactive outside tracker mode.
class FD3D12ResidencyTracker : public UE::RHICore::Residency::IResidencyBackend
{
public:
	static constexpr uint32 TickIntervalMs = 100;

	explicit FD3D12ResidencyTracker(FD3D12Device& InParent);

	UE::RHICore::Residency::FPageableId BeginTracking(ID3D12Pageable* Pageable, uint64 Size, bool bCreatedResident);
	void EndTracking(FD3D12ResidencyHandle* Handle); // Null-safe.
	bool IsResident(UE::RHICore::Residency::FPageableId Id) const;

	// Call right before ExecuteCommandLists.
	void PrepareExecute(FD3D12Queue& Queue, TConstArrayView<FD3D12CommandList*> CommandLists, uint64 CompletionFenceValue);

	// Runs at most every TickIntervalMs.
	void Tick();

	// Reports per-frame deltas and adds this device's gauges to InOutGauges, which ReportGauges emits once for all devices.
	void ReportStats(UE::RHICore::Residency::FResidencyStats& InOutGauges);
	static void ReportGauges(const UE::RHICore::Residency::FResidencyStats& Gauges);

	// Bracket a reserved-resource commit's UpdateTileMappings. The heaps are paged in (with a paging wait on the queue if needed)
	// and recorded as used until a fence EndTileMapping signals after the mappings.
	// IMPORTANT: with nonempty Handles, BeginTileMapping takes TileMappingMutex, which blocks submits (ticks skip) until EndTileMapping releases it.
	// Every Begin needs an End with the same Handles on the same thread, and brackets can't nest.
	void BeginTileMapping(ID3D12CommandQueue* D3DCommandQueue, TConstArrayView<FD3D12ResidencyHandle*> Handles);
	void EndTileMapping(ID3D12CommandQueue* D3DCommandQueue, TConstArrayView<FD3D12ResidencyHandle*> Handles);

	UE::RHICore::Residency::FResidencyTracker* GetTracker() { return Tracker.Get(); }

private:
	virtual TOptional<uint64> MakeResident(TConstArrayView<void*> Objects, uint64 TotalBytes, bool bAllowOverBudget) override;
	virtual void Evict(TConstArrayView<void*> Objects) override;
	virtual uint64 GetCompletedPagingValue() const override;

	void Prepare(ID3D12CommandQueue* D3DCommandQueue, uint32 TrackerQueue, uint64 FenceValue, TConstArrayView<const UE::RHICore::Residency::FResidencySet*> Sets);
	bool UpdateCompletedFences();
	uint32 GetTileMappingSlot(ID3D12CommandQueue* D3DCommandQueue) const;

	// One tile-mapping fence per queue type.
	static constexpr uint32 NumQueueTypes = (uint32)ED3D12QueueType::Count;
	static constexpr uint32 NumTileMappingSlots = NumQueueTypes;

	FD3D12Device* Parent = nullptr;
	TRefCountPtr<ID3D12Device> Device;
	TRefCountPtr<ID3D12Device3> Device3;
	TRefCountPtr<ID3D12Fence> PagingFence;
	uint64 LastPagingValue = 0;
	// Recursive so a missing EndTileMapping followed by a submit or tick on the same thread hits a checkf. On another thread it deadlocks.
	UE::FRecursiveMutex TileMappingMutex;
	bool bInTileMapping = false;
	UE::RHICore::Residency::FResidencySet TileMappingSet; // Reused under TileMappingMutex, so commits don't allocate.
	TRefCountPtr<ID3D12Fence> TileMappingFences[NumTileMappingSlots];
	uint64 TileMappingFenceValues[NumTileMappingSlots] = {};
	std::atomic<double> NextTickTime = 0.0; // Written under TileMappingMutex; also read before it to skip the lock.
	std::atomic<bool> bDeviceRemoved = false;
	UE::RHICore::Residency::FResidencyStats LastReportedStats;
	TUniquePtr<UE::RHICore::Residency::FResidencyTracker> Tracker;
};

// The tracker doesn't track CPU-visible memory (evicting it saves no VRAM and it stays mapped), or memory other GPUs can
// access (their queues' use is invisible to this device's tracker). Virtual GPUs share one device, so any of them can reach any memory.
inline bool D3D12NewResidencyShouldTrack(D3D12_HEAP_TYPE HeapType, const D3D12_HEAP_PROPERTIES* HeapProps, const FD3D12GPUObject& Object)
{
	// On one GPU nothing else can reach memory, whatever the masks say (node masks 0 and 1 both mean node 0). This keeps the rule
	// equal to D3D12CreateNotResidentFlag's on one GPU.
	const bool bOtherGPUsCanAccess = GVirtualMGPU || (GNumExplicitGPUsForRendering > 1 && (Object.GetVisibilityMask() != Object.GetGPUMask()
		|| (HeapProps && (HeapProps->VisibleNodeMask & ~HeapProps->CreationNodeMask) != 0)));
	return !bOtherGPUsCanAccess && IsGPUOnly(HeapType, HeapProps);
}

// D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT for memory the active residency path will page in, otherwise none.
inline D3D12_HEAP_FLAGS D3D12CreateNotResidentFlag(const D3D12_HEAP_PROPERTIES& HeapProps, bool bShouldTrack)
{
	// With multiple or virtual GPUs the tracker skips some memory (see D3D12NewResidencyShouldTrack), so nothing starts evicted.
	const bool bTrackerPagesIn = !D3D12UseResidencyTracker() || (GNumExplicitGPUsForRendering == 1 && !GVirtualMGPU && IsGPUOnly(HeapProps.Type, &HeapProps));
	return !GD3D12StartResourceResident && bShouldTrack && bTrackerPagesIn ? D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT : D3D12_HEAP_FLAG_NONE;
}

// Whether either residency path tracks Handle.
inline bool D3D12IsResidencyTracked(FD3D12ResidencyHandle* Handle)
{
	return D3DX12Residency::IsInitialized(Handle) || (D3D12UseResidencyTracker() && Handle && Handle->PageableId != UE::RHICore::Residency::InvalidPageableId);
}
#endif // ENABLE_RESIDENCY_MANAGEMENT
