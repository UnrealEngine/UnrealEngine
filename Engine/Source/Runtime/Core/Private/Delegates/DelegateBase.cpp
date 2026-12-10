// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Delegates/DelegateBase.h"

#if UE_MODULE_SAFE_DELEGATES
#include "Async/TransactionallySafeMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "CoreGlobals.h"
#include "Delegates/DelegateInstancesImpl.h"
#include "HAL/PlatformStackWalk.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogDelegates, Log, All);

#define UE_DELEGATE_REPORT_LEAKED_BINDINGS (!(UE_BUILD_SHIPPING || UE_BUILD_TEST))

namespace UE::Delegates::Private
{
	// Delegate lifetime settings
	static constexpr uint32 MaxTrackedLibraries = 128;      // Number of dynamic libraries that can be tracked, 128 is very conservative.
	static constexpr int32 MaxUnloadPasses = 8;             // Neutralization passes per unload; the last one skips destructors so recreated bindings cannot keep it going.
	static constexpr int32 MaxReportedBindings = 32;        // How many leaked bindings to report per unloaded library in Debug/Development builds.
	static constexpr int32 SymbolNameLength = 512;          // Buffer size for symbolicated names in leak reports.

	// Constructed in place of a destroyed binding whose library unloaded; every binding derives from TCommonDelegateInstanceState, so it always fits.
	// Holders only ever reach it through GetDelegateInstanceProtected(), which launders the storage pointer; they must not cache an instance pointer across an unload.
	class FDeadDelegateInstance final : public TCommonDelegateInstanceState<void(), FDefaultDelegateUserPolicy>
	{
	public:
		explicit FDeadDelegateInstance(FDelegateHandle InHandle)
		{
			Handle = InHandle;
		}

#if USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME
		FName TryGetBoundFunctionName() const final
		{
			return NAME_None;
		}
#endif

		UObject* GetUObject() const final
		{
			return nullptr;
		}

		const void* GetObjectForTimerManager() const final
		{
			return nullptr;
		}

		uint64 GetBoundProgramCounterForTimerManager() const final
		{
			return 0;
		}

		bool HasSameObject(FDelegateUserObjectConst) const final
		{
			return false;
		}

		bool IsCompactable() const final
		{
			return true;
		}

		bool IsSafeToExecute() const final
		{
			return false;
		}

		void CreateCopy(const FPrivateDelegateAllocation&) const final
		{
		}

		void Execute() const final
		{
			checkNoEntry();
		}

		bool ExecuteIfSafe() const final
		{
			return false;
		}
	};
	static_assert(sizeof(FDeadDelegateInstance) == sizeof(TCommonDelegateInstanceState<void(), FDefaultDelegateUserPolicy>));
	static_assert(alignof(FDeadDelegateInstance) <= alignof(FAlignedInlineDelegateType));

	using UE::Core::Private::FTrackedBindingNode;
	using UE::Core::Private::InvalidSlot;
	using UE::Core::Private::NeutralizingSlot;
	using UE::Core::Private::ReleasedSlot;
	using UE::Core::Private::GetTrackedNode;

	// Per-library table of live bindings; a slot holds the node pointer while live, or the next free index tagged with the low bit while free.
	struct FLibraryLedger
	{
		UE::FTransactionallySafeMutex Lock;
		uint32 FreeHead = InvalidSlot;
		TArray<UPTRINT> Slots;

		static constexpr UPTRINT FreeEntry(uint32 NextFree) { return (UPTRINT(NextFree) << 1) | 1; }
		static constexpr bool IsFreeEntry(UPTRINT Entry) { return (Entry & 1) != 0; }
		static constexpr uint32 NextFreeOf(UPTRINT Entry) { return uint32(Entry >> 1); }
	};
	static_assert(sizeof(UPTRINT) == 8, "The tagged free-list encoding needs the 32-bit slot index plus tag bit to fit a pointer-sized slot");
	static_assert(FLibraryLedger::NextFreeOf(FLibraryLedger::FreeEntry(InvalidSlot)) == InvalidSlot);

	static IDelegateInstance* GetTrackedInstance(const FTrackedBindingNode* Node)
	{
		return std::launder(reinterpret_cast<IDelegateInstance*>((uint8*)Node - Node->InstanceGranules * sizeof(FAlignedInlineDelegateType)));
	}

	// Zero-initialized and never destroyed; the per-binding path reads it without the registry lock.
	static std::atomic<FLibraryLedger*> GLedgers[MaxTrackedLibraries];

	// Library name resolution; intentionally leaked since a library may bind its first delegate during static destruction.
	struct FLibraryRegistryData
	{
		UE::FTransactionallySafeMutex Lock;
		TMap<FName, uint32> LibraryIndices;
	};

	static FLibraryRegistryData& GetLibraryRegistryData()
	{
		static FLibraryRegistryData* Data = new FLibraryRegistryData();
		return *Data;
	}

	static FName GetLibraryKey(FUtf8StringView LibraryName)
	{
		int32 SlashIndex = INDEX_NONE;
		int32 BackslashIndex = INDEX_NONE;
		LibraryName.FindLastChar(UTF8CHAR('/'), SlashIndex);
		LibraryName.FindLastChar(UTF8CHAR('\\'), BackslashIndex);
		return FName(LibraryName.RightChop(FMath::Max(SlashIndex, BackslashIndex) + 1));
	}

	// Published before its token is handed out, and the token travels through a guarded static, so a relaxed load suffices.
	static FLibraryLedger* GetLedger(uint32 LibraryIndex)
	{
		checkSlow(LibraryIndex < MaxTrackedLibraries);
		return GLedgers[LibraryIndex].load(std::memory_order_relaxed);
	}

	static void TrackDelegateRegistration(FLibraryLedger& Ledger, FTrackedBindingNode* Node)
	{
		checkSlow(Node != nullptr && (UPTRINT(Node) & 1) == 0);
		UE::TUniqueLock Lock(Ledger.Lock);
		const uint32 SlotIndex = Ledger.FreeHead;
		if (SlotIndex != InvalidSlot)
		{
			UPTRINT& Slot = Ledger.Slots[SlotIndex];
			Ledger.FreeHead = FLibraryLedger::NextFreeOf(Slot);
			Slot = UPTRINT(Node);
			Node->SlotIndex = SlotIndex;
		}
		else
		{
			Node->SlotIndex = uint32(Ledger.Slots.Add(UPTRINT(Node)));
		}
	}

	static bool UntrackDelegateRegistration(FTrackedBindingNode* Node)
	{
		FLibraryLedger& Ledger = *GetLedger(Node->LibraryIndex);
		UE::TUniqueLock Lock(Ledger.Lock);
		const uint32 SlotIndex = Node->SlotIndex;
		if (SlotIndex == NeutralizingSlot || SlotIndex == ReleasedSlot)
		{
			Node->SlotIndex = ReleasedSlot;
			return true;
		}
		if (SlotIndex != InvalidSlot)
		{
			Ledger.Slots[SlotIndex] = FLibraryLedger::FreeEntry(Ledger.FreeHead);
			Ledger.FreeHead = SlotIndex;
			Node->SlotIndex = InvalidSlot;
		}
		return false;
	}

	static void ReleaseTrackedBlock(FDelegateAllocation& Allocation)
	{
		new (&Allocation.DelegateAllocator) FDelegateAllocatorType::ForElementType<FAlignedInlineDelegateType>();
		Allocation.DelegateSize = 0;
	}
}

namespace UE::Delegates::LibraryRegistry
{
#if UE_DELEGATE_REPORT_LEAKED_BINDINGS
	static void ReportLeakedBinding(const IDelegateInstance* Instance, FUtf8StringView LibraryName)
	{
		ANSICHAR TypeName[Private::SymbolNameLength] = "";
		FPlatformStackWalk::ProgramCounterToHumanReadableString(0, uint64(*reinterpret_cast<void* const*>(Instance)), TypeName, sizeof(TypeName));
		ANSICHAR FunctionName[Private::SymbolNameLength] = "";
		if (const uint64 ProgramCounter = Instance->GetBoundProgramCounterForTimerManager())
		{
			FPlatformStackWalk::ProgramCounterToHumanReadableString(0, ProgramCounter, FunctionName, sizeof(FunctionName));
		}
		UE_LOGF(LogDelegates, Warning, "LibraryRegistry::ReportLeakedBinding: leaked binding from %.*s: type %hs, function %hs, object %p", LibraryName.Len(), LibraryName.GetData(), TypeName, FunctionName, Instance->GetObjectForTimerManager());
	}
#endif

	uint32 RegisterLibrary(FUtf8StringView LibraryName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DelegateLibraryRegistry_RegisterLibrary);

		Private::FLibraryRegistryData& Data = Private::GetLibraryRegistryData();
		UE::TUniqueLock Lock(Data.Lock);

		const FName Name = Private::GetLibraryKey(LibraryName);
		if (const uint32* ExistingIndex = Data.LibraryIndices.Find(Name))
		{
			return *ExistingIndex;
		}

		const uint32 NewIndex = (uint32)Data.LibraryIndices.Num() + 1;
		if (NewIndex >= Private::MaxTrackedLibraries)
		{
			UE_LOGF(LogDelegates, Error, "LibraryRegistry::RegisterLibrary: more than %u dynamic libraries, bindings from %.*s will not be tracked and are unsafe if it unloads",
				Private::MaxTrackedLibraries - 1, LibraryName.Len(), LibraryName.GetData());
			return 0;
		}

		Data.LibraryIndices.Add(Name, NewIndex);
		Private::GLedgers[NewIndex].store(new Private::FLibraryLedger(), std::memory_order_release);
		UE_LOGF(LogDelegates, Verbose, "LibraryRegistry::RegisterLibrary: tracking bindings from %.*s as library %u", LibraryName.Len(), LibraryName.GetData(), NewIndex);
		return NewIndex;
	}

	void OnLibraryUnloaded(FUtf8StringView LibraryName)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DelegateLibraryRegistry_OnLibraryUnloaded);

		check(IsInGameThread());

		Private::FLibraryRegistryData& Data = Private::GetLibraryRegistryData();

		uint32 LibraryIndex = 0;
		{
			UE::TUniqueLock Lock(Data.Lock);
			if (const uint32* FoundIndex = Data.LibraryIndices.Find(Private::GetLibraryKey(LibraryName)))
			{
				LibraryIndex = *FoundIndex;
			}
		}
		if (LibraryIndex == 0)
		{
			UE_LOGF(LogDelegates, Verbose, "LibraryRegistry::OnLibraryUnloaded: no bindings were tracked for %.*s", LibraryName.Len(), LibraryName.GetData());
			return;
		}
		Private::FLibraryLedger* Ledger = Private::GetLedger(LibraryIndex);

		// Pop and neutralize one binding at a time so bindings a destructor unbinds re-entrantly leave the table themselves; repeat while destructors keep binding new ones.
		int32 NumNeutralized = 0;
		for (int32 Pass = 1; ; ++Pass)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(DelegateLibraryRegistry_NeutralizeBindings);
			const bool bRunDestructors = Pass < Private::MaxUnloadPasses;
			int32 NumNeutralizedThisPass = 0;
			for (int32 SlotIndex = 0; ; ++SlotIndex)
			{
				Private::FTrackedBindingNode* Node = nullptr;
				{
					UE::TUniqueLock Lock(Ledger->Lock);
					while (SlotIndex < Ledger->Slots.Num() && Private::FLibraryLedger::IsFreeEntry(Ledger->Slots[SlotIndex]))
					{
						++SlotIndex;
					}
					if (SlotIndex == Ledger->Slots.Num())
					{
						if (NumNeutralizedThisPass == 0)
						{
							Ledger->Slots.Empty();
							Ledger->FreeHead = Private::InvalidSlot;
						}
						break;
					}
					Node = reinterpret_cast<Private::FTrackedBindingNode*>(Ledger->Slots[SlotIndex]);
					Node->SlotIndex = Private::NeutralizingSlot;
					Ledger->Slots[SlotIndex] = Private::FLibraryLedger::FreeEntry(Ledger->FreeHead);
					Ledger->FreeHead = SlotIndex;
				}

				IDelegateInstance* Instance = Private::GetTrackedInstance(Node);
				check(Node->InstanceGranules * sizeof(FAlignedInlineDelegateType) >= sizeof(Private::FDeadDelegateInstance));
#if UE_DELEGATE_REPORT_LEAKED_BINDINGS
				if (NumNeutralized + NumNeutralizedThisPass < Private::MaxReportedBindings)
				{
					ReportLeakedBinding(Instance, LibraryName);
				}
#endif
				// The destructor runs in place and may destroy, unbind or rebind the owning delegate; an owner that touches the binding meanwhile releases the block to us instead.
				const FDelegateHandle Handle = Instance->GetHandle();
				if (bRunDestructors)
				{
					Instance->~IDelegateInstance();
				}
				{
					UE::TUniqueLock Lock(Ledger->Lock);
					if (Node->SlotIndex == Private::ReleasedSlot)
					{
						FMemory::Free(Instance);
					}
					else
					{
						new (Instance) Private::FDeadDelegateInstance(Handle);
						Node->SlotIndex = Private::InvalidSlot;
					}
				}
				++NumNeutralizedThisPass;
			}

			if (NumNeutralizedThisPass == 0)
			{
				break;
			}
			NumNeutralized += NumNeutralizedThisPass;

			if (!bRunDestructors)
			{
#if !UE_BUILD_SHIPPING
				UE_LOGF(LogDelegates, Fatal, "LibraryRegistry::OnLibraryUnloaded: bindings from %.*s kept being recreated while it unloads; %d were neutralized without running their destructors", LibraryName.Len(), LibraryName.GetData(), NumNeutralizedThisPass);
#endif
				break;
			}
		}

		if (NumNeutralized > 0)
		{
			UE_LOGF(LogDelegates, Log, "LibraryRegistry::OnLibraryUnloaded: neutralized %d delegate bindings on unload of %.*s", NumNeutralized, LibraryName.Len(), LibraryName.GetData());
		}
	}
}

void* UE::Core::Private::DelegateAllocate(size_t Size, FDelegateAllocation& Allocation, uint32 LibraryToken)
{
	using namespace UE::Delegates::Private;

	// Untrack any existing binding
	if (Allocation.DelegateSize < 0 && UntrackDelegateRegistration(GetTrackedNode(Allocation)))
	{
		ReleaseTrackedBlock(Allocation);
	}

	FLibraryLedger* Ledger = LibraryToken != 0 ? GetLedger(LibraryToken) : nullptr;

	const int32 InstanceGranules = int32((Size + sizeof(FAlignedInlineDelegateType) - 1) / sizeof(FAlignedInlineDelegateType));
	const int32 NewDelegateSize = Ledger ? -InstanceGranules : InstanceGranules;
	if (Allocation.DelegateSize != NewDelegateSize)
	{
		Allocation.DelegateAllocator.ResizeAllocation(0, GetDelegateAllocationGranules(NewDelegateSize), sizeof(FAlignedInlineDelegateType));
		Allocation.DelegateSize = NewDelegateSize;
	}

	void* Instance = Allocation.DelegateAllocator.GetAllocation();
	if (Ledger)
	{
		FTrackedBindingNode* Node = GetTrackedNode(Allocation);
		Node->LibraryIndex = LibraryToken;
		Node->InstanceGranules = uint32(InstanceGranules);
		TrackDelegateRegistration(*Ledger, Node);
	}
	return Instance;
}

void* UE::Core::Private::DelegateAllocate(size_t Size, FDelegateAllocation& Allocation)
{
	return DelegateAllocate(Size, Allocation, 0);
}

FORCENOINLINE void UE::Core::Private::DelegateFree(FDelegateAllocation& Allocation)
{
	using namespace UE::Delegates::Private;

	if (Allocation.DelegateSize < 0 && UntrackDelegateRegistration(GetTrackedNode(Allocation)))
	{
		ReleaseTrackedBlock(Allocation);
		return;
	}

	std::launder(reinterpret_cast<IDelegateInstance*>(Allocation.DelegateAllocator.GetAllocation()))->~IDelegateInstance();
	Allocation.DelegateSize = 0;
	FDelegateAllocatorType::ForElementType<FAlignedInlineDelegateType> Empty;
	Allocation.DelegateAllocator.MoveToEmpty(Empty);
}

#else // UE_MODULE_SAFE_DELEGATES

void* UE::Core::Private::DelegateAllocate(size_t Size, FDelegateAllocation& Allocation)
{
	int32 NewDelegateSize = FMath::DivideAndRoundUp((int32)Size, (int32)sizeof(FAlignedInlineDelegateType));
	if (Allocation.DelegateSize != NewDelegateSize)
	{
		Allocation.DelegateAllocator.ResizeAllocation(0, NewDelegateSize, sizeof(FAlignedInlineDelegateType));
		Allocation.DelegateSize = NewDelegateSize;
	}

	return Allocation.DelegateAllocator.GetAllocation();
}

#endif // UE_MODULE_SAFE_DELEGATES
