// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RigLogicModule.h"

#include "RigUnit_RigLogic.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "HAL/PlatformProcess.h"

#if STATS
#include "AutoRTFM.h"
#include "FMemoryResource.h"
#include "HAL/PlatformAtomics.h"
#endif  // STATS

#define LOCTEXT_NAMESPACE "FRigLogicModule"

DEFINE_LOG_CATEGORY(LogRigLogic);

#if STATS
namespace UE::RigLogicModule::Private
{
	// The count is the sizes each allocate and deallocate are handed (pma::PolyAllocator passes both).
	// The atomics run in the open: inside an AutoRTFM transaction an atomic in the closed ends the process. A transaction
	// that aborts takes its allocation back, a free waits for its commit, and the count follows each.
	class FCountedMemoryResource final : public FMemoryResource
	{
	public:
		void* allocate(std::size_t Size, std::size_t Alignment) override
		{
			void* Pointer = FMemoryResource::allocate(Size, Alignment);
			if (Pointer != nullptr)
			{
				UE_AUTORTFM_OPEN
				{
					Add(static_cast<int64>(Size));
				};
				UE_AUTORTFM_ONABORT(this, Size)
				{
					Add(-static_cast<int64>(Size));
				};
			}
			return Pointer;
		}

		void deallocate(void* Pointer, std::size_t Size, std::size_t Alignment) override
		{
			if (Pointer != nullptr)
			{
				UE_AUTORTFM_ONCOMMIT(this, Size)
				{
					Add(-static_cast<int64>(Size));
				};
			}
			FMemoryResource::deallocate(Pointer, Size, Alignment);
		}

		int64 GetLiveBytes() const
		{
			return FPlatformAtomics::AtomicRead(&LiveBytes);
		}

	private:
		void Add(int64 Bytes)
		{
			FPlatformAtomics::InterlockedAdd(&LiveBytes, Bytes);
		}

		alignas(8) volatile int64 LiveBytes = 0;
	};

	static FCountedMemoryResource* GetCountedMemoryResources()
	{
		// Leaked on purpose: no destructor runs at the process's exit ahead of a rig, an instance or a reader still to be
		// freed. The local is initialized at the first call, thread-safe, so no static initialization order reaches it;
		// in the open, so a transaction that aborts never takes it back.
		FCountedMemoryResource* Resources = nullptr;
		UE_AUTORTFM_OPEN
		{
			static FCountedMemoryResource* const Made = new FCountedMemoryResource[static_cast<int32>(EMemoryCategory::Num)];
			Resources = Made;
		};
		return Resources;
	}

	FMemoryResource* GetCountedMemoryResource(EMemoryCategory Category)
	{
		check(Category < EMemoryCategory::Num);
		return &GetCountedMemoryResources()[static_cast<int32>(Category)];
	}
}

namespace UE::RigLogicModule
{
	int64 GetLiveBytes(EMemoryCategory Category)
	{
		check(Category < EMemoryCategory::Num);
		int64 Bytes = 0;
		UE_AUTORTFM_OPEN
		{
			Bytes = Private::GetCountedMemoryResources()[static_cast<int32>(Category)].GetLiveBytes();
		};
		return Bytes;
	}
}
#endif  // STATS

void FRigLogicModule::StartupModule()
{

}

void FRigLogicModule::ShutdownModule()
{

}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FRigLogicModule, RigLogicModule)

