// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/ObjectHandleTracking.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeRWLock.h"
#include "AutoRTFM.h"

#if UE_WITH_OBJECT_HANDLE_TRACKING

// Lock for the object handle tracking callbacks, with the read side free of atomic read-modify-writes and fences: a cook
// runs the read callbacks about a billion times, mostly on the game thread. Each thread that takes a read lock owns a
// counter of the read locks it currently holds (its ReadLockCount, above 1 when read locks nest). An outermost read lock
// stores 1 to that counter and then checks the writer flag; the writer sets the flag, issues an asymmetric heavy fence so
// that either it sees the reader's count or the reader sees the flag, and then checks that every reader's count is 0. A
// nested read lock only increments the count, since the outer one already keeps writers out.
// Readers have priority, as they did with the atomic counter this replaces: a writer never blocks a read lock while it
// waits for active readers, including the first read lock of a thread, and is only granted the lock once no thread holds
// a read lock. Writers are serialized by their own mutex; the mutex that guards the list of readers is only held while
// a reader is added or removed and while a writer scans the list, never while a writer waits.
// The write side is expensive, so adding and removing callbacks must stay rare: each attempt issues a process-wide memory
// barrier (an interrupt to every processor running a thread of the process) and scans every thread's counter.
// On platforms without asymmetric fences, the same stores and loads are sequentially consistent instead, which gives the
// same guarantee at the cost of a store-load barrier on each outermost read lock, still without sharing a cache line
// between readers.
class FAsymmetricRWLock
{
#if PLATFORM_SUPPORTS_ASYMMETRIC_FENCES
	static constexpr std::memory_order StoreOrder = std::memory_order_relaxed;
	static constexpr std::memory_order LoadOrder = std::memory_order_acquire;
#else
	static constexpr std::memory_order StoreOrder = std::memory_order_seq_cst;
	static constexpr std::memory_order LoadOrder = std::memory_order_seq_cst;
#endif

public:
	void ReadLock()
	{
		FReader& Reader = GetReader();
		const int32 ReadLockCount = Reader.ReadLockCount.load(std::memory_order_relaxed);
		if (ReadLockCount > 0)
		{
			// The outer read lock keeps the count above 0, so no writer can take the lock until it is released.
			Reader.ReadLockCount.store(ReadLockCount + 1, std::memory_order_relaxed);
			return;
		}
		for (;;)
		{
			Reader.ReadLockCount.store(1, StoreOrder);
#if PLATFORM_SUPPORTS_ASYMMETRIC_FENCES
			FPlatformMisc::AsymmetricThreadFenceLight();
#endif
			if (!bWriteLocked.load(LoadOrder))
			{
				return;
			}
			Reader.ReadLockCount.store(0, std::memory_order_relaxed);
			while (bWriteLocked.load(std::memory_order_relaxed))
			{
				FPlatformProcess::Yield();
			}
		}
	}

	void ReadUnlock()
	{
		FReader& Reader = GetReader();
		Reader.ReadLockCount.store(Reader.ReadLockCount.load(std::memory_order_relaxed) - 1, std::memory_order_release);
	}

	void WriteLock()
	{
		WritersMutex.Lock();
		for (;;)
		{
			bWriteLocked.store(true, StoreOrder);
#if PLATFORM_SUPPORTS_ASYMMETRIC_FENCES
			FPlatformMisc::AsymmetricThreadFenceHeavy();
#endif
			if (AreAllReadersIdle())
			{
				return;
			}
			// Clear the flag so that readers are not blocked while this writer waits for the active ones, and only set it
			// again once they look idle. Release, as in WriteUnlock: a reader that loads this value must see the callbacks
			// written under the previous write lock.
			bWriteLocked.store(false, std::memory_order_release);
			do
			{
				FPlatformProcess::Yield();
			}
			while (!AreAllReadersIdle());
		}
	}

	void WriteUnlock()
	{
		bWriteLocked.store(false, std::memory_order_release);
		WritersMutex.Unlock();
	}

private:
	struct alignas(PLATFORM_CACHE_LINE_SIZE) FReader
	{
		std::atomic<int32> ReadLockCount = 0;
		FReader* Next = nullptr;
	};

	// Unregisters the thread's reader when the thread exits.
	struct FReaderRegistration
	{
		FAsymmetricRWLock* Lock = nullptr;
		FReader* Reader = nullptr;

		~FReaderRegistration()
		{
			if (Lock)
			{
				Lock->UnregisterReader(*Reader);
			}
			ThreadReader = nullptr;
			bThreadExiting = true;
		}
	};

	FReader& GetReader()
	{
		if (FReader* Reader = ThreadReader)
		{
			return *Reader;
		}
		return RegisterReader();
	}

	FORCENOINLINE FReader& RegisterReader()
	{
		FReader* Reader = new FReader();
		{
			UE::TUniqueLock _(ReadersMutex);
			Reader->Next = Readers;
			Readers = Reader;
		}
		ThreadReader = Reader;
		// A read during the destruction of other thread locals, after this thread's registration was destroyed, gets a
		// reader that stays registered for the rest of the process.
		if (!bThreadExiting)
		{
			static thread_local FReaderRegistration Registration;
			Registration.Lock = this;
			Registration.Reader = Reader;
		}
		return *Reader;
	}

	void UnregisterReader(FReader& Reader)
	{
		{
			UE::TUniqueLock _(ReadersMutex);
			for (FReader** Link = &Readers; *Link; Link = &(*Link)->Next)
			{
				if (*Link == &Reader)
				{
					*Link = Reader.Next;
					break;
				}
			}
		}
		delete &Reader;
	}

	// Scanning under ReadersMutex keeps the list stable. When the writer flag is set before the scan, a reader added after the
	// scan is added under the same mutex, so it sees the flag when it checks it.
	bool AreAllReadersIdle() const
	{
		UE::TUniqueLock _(ReadersMutex);
		for (const FReader* Reader = Readers; Reader; Reader = Reader->Next)
		{
			if (Reader->ReadLockCount.load(LoadOrder) != 0)
			{
				return false;
			}
		}
		return true;
	}

	// Only the one lock instance below uses these thread locals.
	static thread_local FReader* ThreadReader;
	static thread_local bool bThreadExiting;

	UE::FMutex WritersMutex;
	mutable UE::FMutex ReadersMutex;
	FReader* Readers = nullptr;
	alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<bool> bWriteLocked = false;
};

thread_local FAsymmetricRWLock::FReader* FAsymmetricRWLock::ThreadReader = nullptr;
thread_local bool FAsymmetricRWLock::bThreadExiting = false;

class FAsymmetricReadScopeLock
{
public:
	explicit FAsymmetricReadScopeLock(FAsymmetricRWLock& InLock)
		: Lock(InLock)
	{
		Lock.ReadLock();
	}

	~FAsymmetricReadScopeLock()
	{
		Lock.ReadUnlock();
	}

private:
	FAsymmetricRWLock& Lock;
};

class FAsymmetricWriteScopeLock
{
public:
	explicit FAsymmetricWriteScopeLock(FAsymmetricRWLock& InLock)
		: Lock(InLock)
	{
		Lock.WriteLock();
	}

	~FAsymmetricWriteScopeLock()
	{
		Lock.WriteUnlock();
	}

private:
	FAsymmetricRWLock& Lock;
};

namespace UE::CoreUObject
{
	namespace Private
	{
		COREUOBJECT_API std::atomic<int32> HandleReadCallbackQuantity = 0;

		struct FObjectHandleCallbacks;
		// Set when the first read callback is added, so OnHandleReadInternal does not pay for the function-local static's
		// initialization check on every read. HandleReadCallbackQuantity is only non-zero after this is set.
		static std::atomic<FObjectHandleCallbacks*> GObjectHandleCallbacks = nullptr;

		struct FObjectHandleCallbacks
		{
			static FObjectHandleCallbacks& Get()
			{
				static FObjectHandleCallbacks Callbacks;
				return Callbacks;
			}

			void OnHandleRead(TArrayView<const UObject* const> Objects)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricReadScopeLock _(HandleLock);
					for (auto&& Pair : ReadHandleCallbacks)
					{
						Pair.Value(Objects);
					}
				};
			}

			void OnHandleRead(const UObject* Object)
			{
				OnHandleRead(TArrayView<const UObject* const>(&Object, 1));
			}

			void OnClassReferenceResolved(const FObjectRef& ObjectRef, UPackage* Package, UClass* Class)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricReadScopeLock _(HandleLock);
					for (auto&& Pair : ClassResolvedCallbacks)
					{
						Pair.Value(ObjectRef, Package, Class);
					}
				};
			}

			void OnReferenceResolved(const FObjectRef& ObjectRef, UPackage* Package, UObject* Object)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricReadScopeLock _(HandleLock);
					for (auto&& Pair : HandleResolvedCallbacks)
					{
						Pair.Value(ObjectRef, Package, Object);
					}
				};
			}

			void OnReferenceLoaded(const FObjectRef& ObjectRef, UPackage* Package, UObject* Object)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricReadScopeLock _(HandleLock);
					for (auto&& Pair : HandleLoadedCallbacks)
					{
						Pair.Value(ObjectRef, Package, Object);
					}
				};
			}

			void OnClassLoadFailed(const FTopLevelAssetPath& ClassPath)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricReadScopeLock _(HandleLock);
					for (auto&& Pair : HandleClassLoadFailedCallbacks)
					{
						Pair.Value(ClassPath);
					}
				};
			}

			FObjectHandleTrackingCallbackId AddObjectHandleReadCallback(FObjectHandleReadFunc Func)
			{
				FObjectHandleTrackingCallbackId Result;
				UE_AUTORTFM_OPEN
				{
					if (!GObjectHandleCallbacks.load(std::memory_order_relaxed))
					{
						GObjectHandleCallbacks.store(this, std::memory_order_release);
					}
					HandleReadCallbackQuantity.fetch_add(1, std::memory_order_relaxed);
					FAsymmetricWriteScopeLock _(HandleLock);
					NextHandleId++;
					ReadHandleCallbacks.Add({ NextHandleId, Func });
					Result = FObjectHandleTrackingCallbackId{ NextHandleId };
				};
				return Result;
			}

			void RemoveObjectHandleReadCallback(FObjectHandleTrackingCallbackId Handle)
			{
				UE_AUTORTFM_OPEN
				{
					HandleReadCallbackQuantity.fetch_sub(1, std::memory_order_relaxed);
					FAsymmetricWriteScopeLock _(HandleLock);
					for (int32 i = ReadHandleCallbacks.Num() - 1; i >= 0; --i)
					{
						auto& Pair = ReadHandleCallbacks[i];
						if (Pair.Key == Handle.Id)
						{
							ReadHandleCallbacks.RemoveAt(i);
						}
					}
				};
			}

			FObjectHandleTrackingCallbackId AddObjectHandleClassResolvedCallback(FObjectHandleClassResolvedFunc Func)
			{
				FObjectHandleTrackingCallbackId Result;
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					NextHandleId++;
					ClassResolvedCallbacks.Add({ NextHandleId, Func });
					Result = FObjectHandleTrackingCallbackId{ NextHandleId };
				};
				return Result;
			}

			void RemoveObjectHandleClassResolvedCallback(FObjectHandleTrackingCallbackId Handle)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					for (int32 i = ClassResolvedCallbacks.Num() - 1; i >= 0; --i)
					{
						auto& Pair = ClassResolvedCallbacks[i];
						if (Pair.Key == Handle.Id)
						{
							ClassResolvedCallbacks.RemoveAt(i);
						}
					}
				};
			}

			FObjectHandleTrackingCallbackId AddObjectHandleReferenceResolvedCallback(FObjectHandleReferenceResolvedFunc Func)
			{
				FObjectHandleTrackingCallbackId Result;
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					NextHandleId++;
					HandleResolvedCallbacks.Add({ NextHandleId, Func });
					Result = FObjectHandleTrackingCallbackId{ NextHandleId };
				};
				return Result;
			}

			void RemoveObjectHandleReferenceResolvedCallback(FObjectHandleTrackingCallbackId Handle)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					for (int32 i = HandleResolvedCallbacks.Num() - 1; i >= 0; --i)
					{
						auto& Pair = HandleResolvedCallbacks[i];
						if (Pair.Key == Handle.Id)
						{
							HandleResolvedCallbacks.RemoveAt(i);
						}
					}
				};
			}

			FObjectHandleTrackingCallbackId AddObjectHandleReferenceLoadedCallback(FObjectHandleReferenceLoadedFunc Func)
			{
				FObjectHandleTrackingCallbackId Result;
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					NextHandleId++;
					HandleLoadedCallbacks.Add({ NextHandleId, Func });
					Result = FObjectHandleTrackingCallbackId{ NextHandleId };
				};
				return Result;
			}

			void RemoveObjectHandleReferenceLoadedCallback(FObjectHandleTrackingCallbackId Handle)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					for (int32 i = HandleLoadedCallbacks.Num() - 1; i >= 0; --i)
					{
						auto& Pair = HandleLoadedCallbacks[i];
						if (Pair.Key == Handle.Id)
						{
							HandleLoadedCallbacks.RemoveAt(i);
						}
					}
				};
			}

			FObjectHandleTrackingCallbackId AddObjectHandleClassLoadFailedCallback(FObjectHandleClassLoadFailedFunc Func)
			{
				FObjectHandleTrackingCallbackId Result;
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					NextHandleId++;
					HandleClassLoadFailedCallbacks.Add({ NextHandleId, Func });
					Result = FObjectHandleTrackingCallbackId{ NextHandleId };
				};
				return Result;
			}

			void RemoveObjectHandleClassLoadFailedCallback(FObjectHandleTrackingCallbackId Handle)
			{
				UE_AUTORTFM_OPEN
				{
					FAsymmetricWriteScopeLock _(HandleLock);
					for (int32 i = HandleClassLoadFailedCallbacks.Num() - 1; i >= 0; --i)
					{
						auto& Pair = HandleClassLoadFailedCallbacks[i];
						if (Pair.Key == Handle.Id)
						{
							HandleClassLoadFailedCallbacks.RemoveAt(i);
						}
					}
				};
			}

		private:
			int32 NextHandleId = 0;
			TArray<TTuple<int32, FObjectHandleReadFunc>> ReadHandleCallbacks;
			TArray<TTuple<int32, FObjectHandleClassResolvedFunc>> ClassResolvedCallbacks;
			TArray<TTuple<int32, FObjectHandleReferenceResolvedFunc>> HandleResolvedCallbacks;
			TArray<TTuple<int32, FObjectHandleReferenceLoadedFunc>> HandleLoadedCallbacks;
			TArray<TTuple<int32, FObjectHandleClassLoadFailedFunc>> HandleClassLoadFailedCallbacks;

			//using a single lock as currently there is not any contention. could add separate locks for each list. 
			FAsymmetricRWLock HandleLock;
		};

		void OnHandleReadInternal(TArrayView<const UObject* const> Objects)
		{
			if (FObjectHandleCallbacks* Callbacks = GObjectHandleCallbacks.load(std::memory_order_acquire))
			{
				Callbacks->OnHandleRead(Objects);
			}
		}

		void OnHandleReadInternal(const UObject* Object)
		{
			if (FObjectHandleCallbacks* Callbacks = GObjectHandleCallbacks.load(std::memory_order_acquire))
			{
				Callbacks->OnHandleRead(Object);
			}
		}

		void OnClassReferenceResolved(const FObjectRef& ObjectRef, UPackage* Package, UClass* Class)
		{
			FObjectHandleCallbacks::Get().OnClassReferenceResolved(ObjectRef, Package, Class);
		}

		void OnReferenceResolved(const FObjectRef& ObjectRef, UPackage* Package, UObject* Object)
		{
			FObjectHandleCallbacks::Get().OnReferenceResolved(ObjectRef, Package, Object);
		}

		void OnReferenceLoaded(const FObjectRef& ObjectRef, UPackage* Package, UObject* Object)
		{
			FObjectHandleCallbacks::Get().OnReferenceLoaded(ObjectRef, Package, Object);
		}

		void OnClassLoadFailed(const FTopLevelAssetPath& ClassPath)
		{
			FObjectHandleCallbacks::Get().OnClassLoadFailed(ClassPath);
		}
	}

	FObjectHandleTrackingCallbackId AddObjectHandleReadCallback(FObjectHandleReadFunc Func)
	{
		using namespace UE::CoreUObject::Private;
		return FObjectHandleCallbacks::Get().AddObjectHandleReadCallback(Func);
	}

	void RemoveObjectHandleReadCallback(FObjectHandleTrackingCallbackId Handle)
	{
		using namespace UE::CoreUObject::Private;
		FObjectHandleCallbacks::Get().RemoveObjectHandleReadCallback(Handle);
	}

	FObjectHandleTrackingCallbackId AddObjectHandleClassResolvedCallback(FObjectHandleClassResolvedFunc Func)
	{
		using namespace UE::CoreUObject::Private;
		return FObjectHandleCallbacks::Get().AddObjectHandleClassResolvedCallback(Func);
	}

	void RemoveObjectHandleClassResolvedCallback(FObjectHandleTrackingCallbackId Handle)
	{
		using namespace UE::CoreUObject::Private;
		FObjectHandleCallbacks::Get().RemoveObjectHandleClassResolvedCallback(Handle);
	}

	FObjectHandleTrackingCallbackId AddObjectHandleReferenceResolvedCallback(FObjectHandleReferenceResolvedFunc Func)
	{
		using namespace UE::CoreUObject::Private;
		return FObjectHandleCallbacks::Get().AddObjectHandleReferenceResolvedCallback(Func);
	}

	void RemoveObjectHandleReferenceResolvedCallback(FObjectHandleTrackingCallbackId Handle)
	{
		using namespace UE::CoreUObject::Private;
		FObjectHandleCallbacks::Get().RemoveObjectHandleReferenceResolvedCallback(Handle);
	}

	FObjectHandleTrackingCallbackId AddObjectHandleReferenceLoadedCallback(FObjectHandleReferenceLoadedFunc Func)
	{
		using namespace UE::CoreUObject::Private;
		return FObjectHandleCallbacks::Get().AddObjectHandleReferenceLoadedCallback(Func);
	}

	void RemoveObjectHandleReferenceLoadedCallback(FObjectHandleTrackingCallbackId Handle)
	{
		using namespace UE::CoreUObject::Private;
		FObjectHandleCallbacks::Get().RemoveObjectHandleReferenceLoadedCallback(Handle);
	}

	FObjectHandleTrackingCallbackId AddObjectHandleClassLoadFailedCallback(FObjectHandleClassLoadFailedFunc Func)
	{
		using namespace UE::CoreUObject::Private;
		return FObjectHandleCallbacks::Get().AddObjectHandleClassLoadFailedCallback(Func);
	}

	void RemoveObjectHandleClassLoadFailedCallback(FObjectHandleTrackingCallbackId Handle)
	{
		using namespace UE::CoreUObject::Private;
		FObjectHandleCallbacks::Get().RemoveObjectHandleClassLoadFailedCallback(Handle);
	}
}
#endif // UE_WITH_OBJECT_HANDLE_TRACKING
