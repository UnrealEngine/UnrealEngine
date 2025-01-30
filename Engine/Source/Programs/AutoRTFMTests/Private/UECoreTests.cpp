// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/AutoRTFM.h"
#include "Catch2Includes.h"
#include "Async/TransactionallySafeMutex.h"
#include "Async/ParallelFor.h"
#include "AssetRegistry/AssetDataTagMap.h"
#include "AutoRTFM/AutoRTFMTesting.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/IConsoleManager.h"
#include "HAL/MallocLeakDetection.h"
#include "HAL/ThreadSingleton.h"
#include "Internationalization/TextCache.h"
#include "Internationalization/TextFormatter.h"
#include "Internationalization/TextHistory.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Serialization/CustomVersion.h"
#include "UObject/CoreRedirects.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "MyAutoRTFMTestObject.h"
#include "Containers/Queue.h"
#include "Misc/CString.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeRWLock.h"
#include "StructUtils/PropertyBag.h"
#include "Utils.h"
#include <thread>
#include <mutex>

DEFINE_LOG_CATEGORY_STATIC(LogAutoRTFM_UECoreTests, Log, All)

TEST_CASE("UECore.FDelegateHandle")
{
	FDelegateHandle Handle;

	SECTION("With Abort")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
		{
			Handle = FDelegateHandle(FDelegateHandle::GenerateNewHandle);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(!Handle.IsValid());
	}

	REQUIRE(!Handle.IsValid());

	SECTION("With Commit")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
		{
			Handle = FDelegateHandle(FDelegateHandle::GenerateNewHandle);
		});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(Handle.IsValid());
	}
}

TEST_CASE("UECore.TThreadSingleton")
{
	struct MyStruct : TThreadSingleton<MyStruct>
	{
		int I;
		float F;
	};

	SECTION("TryGet First Time")
	{
		REQUIRE(nullptr == TThreadSingleton<MyStruct>::TryGet());

		// Set to something that isn't nullptr because TryGet will return that!
		MyStruct* Singleton;
		uintptr_t Data = 0x12345678abcdef00;
		memcpy(&Singleton, &Data, sizeof(Singleton));

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
		{
			Singleton = TThreadSingleton<MyStruct>::TryGet();
		});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(nullptr == Singleton);
	}

	SECTION("Get")
	{
		MALLOCLEAK_IGNORE_SCOPE(); // TThreadSingleton will appear as a leak.

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				TThreadSingleton<MyStruct>::Get().I = 42;
				TThreadSingleton<MyStruct>::Get().F = 42.0f;
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		// The singleton *will remain* initialized though, even though we got it in
		// a transaction, because we have to do the singleton creation in the open.
		//
		// commenting out due to changes to this singleton structure under the hood, remove if no longer needed!
		// REQUIRE(nullptr != TThreadSingleton<MyStruct>::TryGet());

		// But any *changes* to the singleton data will be rolled back.
		REQUIRE(0 == TThreadSingleton<MyStruct>::Get().I);
		REQUIRE(0.0f == TThreadSingleton<MyStruct>::Get().F);

		Result = AutoRTFM::Transact([&]()
			{
				TThreadSingleton<MyStruct>::Get().I = 42;
				TThreadSingleton<MyStruct>::Get().F = 42.0f;
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		REQUIRE(42 == TThreadSingleton<MyStruct>::Get().I);
		REQUIRE(42.0f == TThreadSingleton<MyStruct>::Get().F);
	}

	SECTION("TryGet Second Time")
	{
		REQUIRE(nullptr != TThreadSingleton<MyStruct>::TryGet());

		MyStruct* Singleton = nullptr;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				Singleton = TThreadSingleton<MyStruct>::TryGet();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(nullptr != Singleton);
	}
}

TEST_CASE("UECore.FTextHistory")
{
	struct MyTextHistory final : FTextHistory_Base
	{
		// Need this to always return true so we hit the fun transactional bits!
		bool CanUpdateDisplayString() override
		{
			return true;
		}

		MyTextHistory(const FTextId& InTextId, FString&& InSourceString) : FTextHistory_Base(InTextId, MoveTemp(InSourceString)) {}
	};

	FTextKey Namespace("NAMESPACE");
	FTextKey Key("KEY");
	FTextId TextId(Namespace, Key);
	FString String("WOWWEE");

	MyTextHistory History(TextId, MoveTemp(String));

	SECTION("With Abort")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				History.UpdateDisplayStringIfOutOfDate();
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
	}

	SECTION("With Commit")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				History.UpdateDisplayStringIfOutOfDate();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}
}

TEST_CASE("UECore.FCustomVersionContainer")
{
	FCustomVersionContainer Container;
	FGuid Guid(42, 42, 42, 42);

	FCustomVersionRegistration Register(Guid, 0, TEXT("WOWWEE"));

	REQUIRE(nullptr == Container.GetVersion(Guid));

	SECTION("With Abort")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				// The first time the version will be new.
				Container.SetVersionUsingRegistry(Guid);

				// The second time we should hit the cache the first one created.
				Container.SetVersionUsingRegistry(Guid);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(nullptr == Container.GetVersion(Guid));
	}

	SECTION("With Commit")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				// The first time the version will be new.
				Container.SetVersionUsingRegistry(Guid);

				// The second time we should hit the cache the first one created.
				Container.SetVersionUsingRegistry(Guid);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(nullptr != Container.GetVersion(Guid));
	}
}

TEST_CASE("UECore.FName")
{
	SECTION("EName Constructor")
	{
		FName Name;

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Name = FName(EName::Timer);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(Name.IsNone());
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Name = FName(EName::Timer);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(EName::Timer == *Name.ToEName());
		}
	}

	SECTION("String Constructor")
	{
		FName Name;

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Name = FName(TEXT("WOWWEE"), 42);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(Name.IsNone());
		}

		SECTION("Check FName was cached")
		{
			bool bWasCached = false;

			for (const FNameEntry* const Entry : FName::DebugDump())
			{
				// Even though we aborted the transaction above, the actual backing data store of
				// the FName system that deduplicates names will contain our name (the nature of
				// the global shared caching infrastructure means we cannot just throw away the
				// FName in the shared cache because it *could* have also been requested in the
				// open and we'd be stomping on that legit use of it!).
				if (0 != Entry->GetNameLength() && (TEXT("WOWWEE") == Entry->GetPlainNameString()))
				{
					bWasCached = true;
				}
			}

			REQUIRE(bWasCached);
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Name = FName(TEXT("WOWWEE"), 42);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(TEXT("WOWWEE") == Name.GetPlainNameString());
			REQUIRE(42 == Name.GetNumber());
		}
	}
}

TEST_CASE("UECore.STATIC_FUNCTION_FNAME")
{
	FName Name;

	SECTION("With Abort")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				Name = STATIC_FUNCTION_FNAME(TEXT("WOWWEE"));
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(Name.IsNone());
	}

	SECTION("With Commit")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
			{
				Name = STATIC_FUNCTION_FNAME(TEXT("WOWWEE"));
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}
}

TEST_CASE("UECore.TIntrusiveReferenceController")
{
	SECTION("AddSharedReference")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.AddSharedReference();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(1 == Controller.GetSharedReferenceCount());
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.AddSharedReference();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(2 == Controller.GetSharedReferenceCount());
		}
	}

	SECTION("AddWeakReference")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.AddWeakReference();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(1 == Controller.WeakReferenceCount);
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.AddWeakReference();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(2 == Controller.WeakReferenceCount);
		}
	}

	SECTION("ConditionallyAddSharedReference")
	{
		SECTION("With Shared Reference Non Zero")
		{
			SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

			SECTION("With Abort")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Controller.ConditionallyAddSharedReference();
						AutoRTFM::AbortTransaction();
					});

				REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
				REQUIRE(1 == Controller.GetSharedReferenceCount());
			}

			SECTION("With Commit")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Controller.ConditionallyAddSharedReference();
					});

				REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
				REQUIRE(2 == Controller.GetSharedReferenceCount());
			}
		}

		SECTION("With Shared Reference Zero")
		{
			SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

			// This test relies on us having a weak reference but no strong references to the object.
			Controller.AddWeakReference();
			Controller.ReleaseSharedReference();
			REQUIRE(0 == Controller.GetSharedReferenceCount());

			SECTION("With Abort")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Controller.ConditionallyAddSharedReference();
						AutoRTFM::AbortTransaction();
					});

				REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
				REQUIRE(0 == Controller.GetSharedReferenceCount());
			}

			SECTION("With Commit")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Controller.ConditionallyAddSharedReference();
					});

				REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
				REQUIRE(0 == Controller.GetSharedReferenceCount());
			}
		}
	}

	SECTION("GetSharedReferenceCount")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		SECTION("With Abort")
		{
			int32 Count = 0;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Count = Controller.GetSharedReferenceCount();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(0 == Count);
		}

		SECTION("With Commit")
		{
			int32 Count = 0;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Count = Controller.GetSharedReferenceCount();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(1 == Count);
		}
	}

	SECTION("IsUnique")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		SECTION("True")
		{
			bool Unique = false;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Unique = Controller.IsUnique();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(Unique);
		}

		SECTION("False")
		{
			// Add a count to make us not unique.
			Controller.AddSharedReference();

			bool Unique = true;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Unique = Controller.IsUnique();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(!Unique);
		}
	}

	SECTION("ReleaseSharedReference")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		// We don't want the add weak reference deleter to trigger in this test so add another to its count.
		Controller.AddWeakReference();

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.ReleaseSharedReference();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(1 == Controller.GetSharedReferenceCount());
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller.ReleaseSharedReference();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		}
	}

	SECTION("ReleaseWeakReference")
	{
		auto* Controller = new SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe>(42);

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller->ReleaseWeakReference();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(1 == Controller->WeakReferenceCount);
			delete Controller;
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Controller->ReleaseWeakReference();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		}
	}

	SECTION("GetObjectPtr")
	{
		SharedPointerInternals::TIntrusiveReferenceController<int, ESPMode::ThreadSafe> Controller(42);

		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					*Controller.GetObjectPtr() = 13;
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(42 == *Controller.GetObjectPtr());
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					*Controller.GetObjectPtr() = 13;
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(13 == *Controller.GetObjectPtr());
		}
	}
}

TEST_CASE("UECore.FText")
{
	FText Text;
	REQUIRE(Text.IsEmpty());

	SECTION("FromString")
	{
		SECTION("With Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Text = FText::FromString(FString(TEXT("Sheesh")));
				AutoRTFM::AbortTransaction();
			});
			REQUIRE(Text.IsEmpty());
		}

		SECTION("With Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Text = FText::FromString(FString(TEXT("Sheesh")));
			});
			REQUIRE(!Text.IsEmpty());
			REQUIRE(Text.ToString() == TEXT("Sheesh"));
		}
	}

	SECTION("Format")
	{
		SECTION("With Abort")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Text = FText::Format(NSLOCTEXT("Cat", "Dog", "Fish[{0}]"), uint64(255));
			});
			REQUIRE(!Text.IsEmpty());
			REQUIRE(Text.ToString() == TEXT("Fish[255]"));
		}

		SECTION("With Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Text = FText::Format(NSLOCTEXT("Cat", "Dog", "Fish[{0}]"), uint64(255));
			});
			REQUIRE(!Text.IsEmpty());
			REQUIRE(Text.ToString() == TEXT("Fish[255]"));
		}
	}
}

TEST_CASE("UECore.FTextCache")
{
	// FTextCache is a singleton. Grab its reference.
	FTextCache& Cache = FTextCache::Get();

	// Use a fixed cache key for the tests below.
	const FTextId Key{TEXT("NAMESPACE"), TEXT("KEY")};

	// As FTextCache does not supply any way to query what's held in the cache,
	// the best we can do here is to call FindOrCache() and check the returned
	// FText strings are as expected.
	auto CheckCacheHealthy = [&]
	{
		FText LookupA = Cache.FindOrCache(TEXT("VALUE"), Key);
		REQUIRE(LookupA.ToString() == TEXT("VALUE"));
		FText LookupB = Cache.FindOrCache(TEXT("REPLACEMENT"), Key);
		REQUIRE(LookupB.ToString() == TEXT("REPLACEMENT"));
		Cache.RemoveCache(Key);
	};

	SECTION("FindOrCache() Add new")
	{
		SECTION("With Abort")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("VALUE"), Key);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

			CheckCacheHealthy();
		}

		SECTION("With Commit")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("VALUE"), Key);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

			CheckCacheHealthy();
		}
	}

	SECTION("FindOrCache() Replace with same value")
	{
		SECTION("With Abort")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("VALUE"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("REPLACEMENT"), Key);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

			CheckCacheHealthy();
		}

		SECTION("With Commit")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("VALUE"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("VALUE"), Key);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

			CheckCacheHealthy();
		}
	}

	SECTION("FindOrCache() Replace with different value")
	{
		SECTION("With Abort")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("ORIGINAL"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("REPLACEMENT"), Key);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

			CheckCacheHealthy();
		}

		SECTION("With Commit")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("ORIGINAL"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.FindOrCache(TEXT("REPLACEMENT"), Key);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

			CheckCacheHealthy();
		}
	}

	static constexpr bool bSupportsTransactionalRemoveCache = false; // #jira SOL-6743
	if (!bSupportsTransactionalRemoveCache)
	{
		return;
	}

	SECTION("RemoveCache()")
	{
		SECTION("With Abort")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("VALUE"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.RemoveCache(Key);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

			CheckCacheHealthy();
		}

		SECTION("With Commit")
		{
			// Add an entry to the cache before the transaction
			Cache.FindOrCache(TEXT("VALUE"), Key);

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
				{
					Cache.RemoveCache(Key);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

			CheckCacheHealthy();
		}
	}


	SECTION("Mixed Closed & Open")
	{
		SECTION("Closed: FindOrCache() Open: RemoveCache()")
		{
			SECTION("With Abort")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Cache.FindOrCache(TEXT("VALUE"), Key);
						AutoRTFM::Open([&]{ Cache.RemoveCache(Key); });
						AutoRTFM::AbortTransaction();
					});

				REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

				CheckCacheHealthy();
			}

			SECTION("With Commit")
			{
				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]()
					{
						Cache.FindOrCache(TEXT("VALUE"), Key);
						AutoRTFM::Open([&]{ Cache.RemoveCache(Key); });
					});

				REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

				CheckCacheHealthy();
			}
		}
	}
}

TEST_CASE("UECore.FUObjectItem")
{
	SECTION("CreateStatID First In Open")
	{
		FUObjectItem Item;
		Item.Object = NewObject<UMyAutoRTFMTestObject>();
		Item.CreateStatID();

		PROFILER_CHAR* const StatIDStringStorage = Item.StatIDStringStorage;

		// If we abort then we won't change anything.
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Item.CreateStatID();
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(StatIDStringStorage == Item.StatIDStringStorage);

		// But also if we commit we likewise won't change anything because
		// the string storage was already created before the transaction
		// began.
		Result = AutoRTFM::Transact([&]
			{
				Item.CreateStatID();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(StatIDStringStorage == Item.StatIDStringStorage);
	}

	SECTION("CreateStatID First In Closed")
	{
		FUObjectItem Item;
		Item.Object = NewObject<UMyAutoRTFMTestObject>();
		REQUIRE(nullptr == Item.StatIDStringStorage);
		REQUIRE(!Item.StatID.IsValidStat());

		// If we abort then we won't change anything.
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Item.CreateStatID();
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(nullptr == Item.StatIDStringStorage);
		REQUIRE(!Item.StatID.IsValidStat());

		// If we commit though we'll create the stat ID.
		Result = AutoRTFM::Transact([&]
			{
				Item.CreateStatID();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		REQUIRE(nullptr != Item.StatIDStringStorage);
		REQUIRE(Item.StatID.IsValidStat());
	}

	SECTION("CreateStatID On In-Transaction Object")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FUObjectItem Item;
				Item.Object = NewObject<UMyAutoRTFMTestObject>();
				Item.CreateStatID();

				AutoRTFM::Open([&]
					{
						REQUIRE(nullptr != Item.StatIDStringStorage);
						REQUIRE(Item.StatID.IsValidStat());
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FUObjectItem Item;
				Item.Object = NewObject<UMyAutoRTFMTestObject>();
				Item.CreateStatID();

				AutoRTFM::Open([&]
					{
						REQUIRE(nullptr != Item.StatIDStringStorage);
						REQUIRE(Item.StatID.IsValidStat());
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("CreateStatID In Closed Then Again In Open")
	{
		{
			FUObjectItem Item;
			Item.Object = NewObject<UMyAutoRTFMTestObject>();
			REQUIRE(nullptr == Item.StatIDStringStorage);
			REQUIRE(!Item.StatID.IsValidStat());

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					Item.CreateStatID();

					AutoRTFM::Open([&]
						{
							REQUIRE(nullptr != Item.StatIDStringStorage);
							REQUIRE(Item.StatID.IsValidStat());

							PROFILER_CHAR* const StatIDStringStorage = Item.StatIDStringStorage;

							Item.CreateStatID();

							REQUIRE(StatIDStringStorage == Item.StatIDStringStorage);
							REQUIRE(Item.StatID.IsValidStat());
						});

					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(nullptr == Item.StatIDStringStorage);
			REQUIRE(!Item.StatID.IsValidStat());
		}

		{
			FUObjectItem Item;
			Item.Object = NewObject<UMyAutoRTFMTestObject>();
			REQUIRE(nullptr == Item.StatIDStringStorage);
			REQUIRE(!Item.StatID.IsValidStat());

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					Item.CreateStatID();

					AutoRTFM::Open([&]
						{
							REQUIRE(nullptr != Item.StatIDStringStorage);
							REQUIRE(Item.StatID.IsValidStat());

							PROFILER_CHAR* const StatIDStringStorage = Item.StatIDStringStorage;

							Item.CreateStatID();

							REQUIRE(StatIDStringStorage == Item.StatIDStringStorage);
							REQUIRE(Item.StatID.IsValidStat());
						});
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(nullptr != Item.StatIDStringStorage);
			REQUIRE(Item.StatID.IsValidStat());
		}
	}
}

TEST_CASE("UECore.TScopeLock_TransactionallySafeCriticalSection")
{
	SECTION("Outside Transaction")
	{
		FTransactionallySafeCriticalSection CriticalSection;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TScopeLock Lock(CriticalSection);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TScopeLock Lock(CriticalSection);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;
				UE::TScopeLock Lock(CriticalSection);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;
				UE::TScopeLock Lock(CriticalSection);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(CriticalSection);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(CriticalSection);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(CriticalSection);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeCriticalSection CriticalSection;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(CriticalSection);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}


	SECTION("In Static Local Initializer")
	{
		struct MyStruct final
		{
			FTransactionallySafeCriticalSection CriticalSection;
		};

		auto Lambda = []()
		{
			static MyStruct Mine;
			UE::TScopeLock _(Mine.CriticalSection);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(42 == Lambda());
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(42 == Lambda());
		});

		REQUIRE(42 == Lambda());
	}

	SECTION("In Static Local Initializer Called From Open")
	{
		struct MyStruct final
		{
			FTransactionallySafeCriticalSection CriticalSection;
		};

		auto Lambda = []()
		{
			static MyStruct Mine;
			UE::TScopeLock _(Mine.CriticalSection);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
		});

		REQUIRE(42 == Lambda());
	}

	SECTION("TScopeLock, destruct, memzero, reconstruct")
	{
		FTransactionallySafeCriticalSection CriticalSection;
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				{
					// Lock and then unlock
					UE::TScopeLock Lock(CriticalSection);
				}
				CriticalSection.~FTransactionallySafeCriticalSection();
				memset(&CriticalSection, 0, sizeof(CriticalSection));
				new (&CriticalSection) FTransactionallySafeCriticalSection();
			});
		}
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				{
					// Lock and then unlock
					UE::TScopeLock Lock(CriticalSection);
				}
				CriticalSection.~FTransactionallySafeCriticalSection();
				memset(&CriticalSection, 0, sizeof(CriticalSection));
				new (&CriticalSection) FTransactionallySafeCriticalSection();
				AutoRTFM::AbortTransaction();
			});
		}
	}
}

TEST_CASE("UECore.TransactionallySafeRWScopeLock")
{
	SECTION("Outside Transaction With Read Lock")
	{
		FTransactionallySafeRWLock RWLock;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction With Read Lock")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction With Read Lock")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_ReadOnly);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Outside Transaction With Write Lock")
	{
		FTransactionallySafeRWLock RWLock;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction With Write Lock")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction With Write Lock")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TRWScopeLock Lock(RWLock, FRWScopeLockType::SLT_Write);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}
}

TEST_CASE("UECore.TransactionallySafeReadScopeLock")
{
	SECTION("Outside Transaction")
	{
		FTransactionallySafeRWLock RWLock;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TReadScopeLock Lock(RWLock);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TReadScopeLock Lock(RWLock);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TReadScopeLock Lock(RWLock);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TReadScopeLock Lock(RWLock);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TReadScopeLock Lock(RWLock);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TReadScopeLock Lock(RWLock);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TReadScopeLock Lock(RWLock);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TReadScopeLock Lock(RWLock);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("TReadScopeLock, destruct, memzero, reconstruct")
	{
		FTransactionallySafeRWLock RWLock;
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				{
					// Read-lock and then unlock
					UE::TReadScopeLock Lock(RWLock);
				}
				RWLock.~FTransactionallySafeRWLock();
				memset(&RWLock, 0, sizeof(RWLock));
				new (&RWLock) FTransactionallySafeRWLock();
			});
		}
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				{
					// Read-Lock and then unlock
					UE::TReadScopeLock Lock(RWLock);
				}
				RWLock.~FTransactionallySafeRWLock();
				memset(&RWLock, 0, sizeof(RWLock));
				new (&RWLock) FTransactionallySafeRWLock();
				AutoRTFM::AbortTransaction();
			});
		}
	}
}

TEST_CASE("UECore.TransactionallySafeRWLockTryWriteLock")
{
	SECTION("Outside Transaction")
	{
		FTransactionallySafeRWLock RWLock;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				REQUIRE(RWLock.TryWriteLock());
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				REQUIRE(RWLock.TryWriteLock());
				RWLock.WriteUnlock();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				REQUIRE(RWLock.TryWriteLock());
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				REQUIRE(RWLock.TryWriteLock());
				RWLock.WriteUnlock();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						REQUIRE(RWLock.TryWriteLock());
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						REQUIRE(RWLock.TryWriteLock());
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						REQUIRE(RWLock.TryWriteLock());
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						REQUIRE(RWLock.TryWriteLock());
					});

				RWLock.WriteUnlock();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Multiple TryWriteLocks In Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				REQUIRE(RWLock.TryWriteLock());
				REQUIRE(RWLock.TryWriteLock());
				RWLock.WriteUnlock();
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}
}


TEST_CASE("UECore.TransactionallySafeWriteScopeLock")
{
	SECTION("Outside Transaction")
	{
		FTransactionallySafeRWLock RWLock;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TWriteScopeLock Lock(RWLock);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TWriteScopeLock Lock(RWLock);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TWriteScopeLock Lock(RWLock);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;
				UE::TWriteScopeLock Lock(RWLock);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TWriteScopeLock Lock(RWLock);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TWriteScopeLock Lock(RWLock);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TWriteScopeLock Lock(RWLock);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				FTransactionallySafeRWLock RWLock;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TWriteScopeLock Lock(RWLock);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("TWriteScopeLock, destruct, memzero, reconstruct")
	{
		FTransactionallySafeRWLock RWLock;
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				{
					// Write-lock and then unlock
					UE::TWriteScopeLock Lock(RWLock);
				}
				RWLock.~FTransactionallySafeRWLock();
				memset(&RWLock, 0, sizeof(RWLock));
				new (&RWLock) FTransactionallySafeRWLock();
			});
		}
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				{
					// Write-lock and then unlock
					UE::TWriteScopeLock Lock(RWLock);
				}
				RWLock.~FTransactionallySafeRWLock();
				memset(&RWLock, 0, sizeof(RWLock));
				new (&RWLock) FTransactionallySafeRWLock();
				AutoRTFM::AbortTransaction();
			});
		}
	}
}

TEST_CASE("UECore.TransactionallySafeMutex")
{
	SECTION("Outside Transaction")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::TScopeLock Lock(Mutex);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::TScopeLock Lock(Mutex);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("IsLocked Outside Transaction")
	{
		UE::FTransactionallySafeMutex Mutex;

		REQUIRE(!Mutex.IsLocked());
		Mutex.Lock();
		REQUIRE(Mutex.IsLocked());
		Mutex.Unlock();
		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Inside Transaction")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;
				UE::TScopeLock Lock(Mutex);
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;
				UE::TScopeLock Lock(Mutex);
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("IsLocked Inside Transaction")
	{
		UE::FTransactionallySafeMutex Mutex;
		REQUIRE(!Mutex.IsLocked());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(!Mutex.IsLocked());
			Mutex.Lock();
			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
			REQUIRE(Mutex.IsLocked());
		});

		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Inside Transaction Used In Nested Transaction")
	{
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;

		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(Mutex);
						AutoRTFM::CascadingAbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByCascade == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(Mutex);
						AutoRTFM::AbortTransaction();
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(Mutex);
					});

				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);

		Result = AutoRTFM::Transact([&]
			{
				UE::FTransactionallySafeMutex Mutex;

				InnerResult = AutoRTFM::Transact([&]
					{
						UE::TScopeLock Lock(Mutex);
					});
			});

		REQUIRE(AutoRTFM::ETransactionResult::Committed == InnerResult);
		REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	}

	SECTION("In Static Local Initializer")
	{
		struct MyStruct final
		{
			UE::FTransactionallySafeMutex Mutex;
		};

		auto Lambda = []()
		{
			static MyStruct Mine;
			UE::TScopeLock _(Mine.Mutex);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(42 == Lambda());
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(42 == Lambda());
		});

		REQUIRE(42 == Lambda());
	}

	SECTION("In Static Local Initializer Called From Open")
	{
		struct MyStruct final
		{
			UE::FTransactionallySafeMutex Mutex;
		};

		auto Lambda = []()
		{
			static MyStruct Mine;
			UE::TScopeLock _(Mine.Mutex);
			return 42;
		};

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(42 == Lambda());

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Open([&] { REQUIRE(42 == Lambda()); });
		});

		REQUIRE(42 == Lambda());
	}

	SECTION("Delete Heap Allocated Mutex")
	{
		SECTION("SingleThread") // Mutex owned and destructed by this thread
		{
			UE::FTransactionallySafeMutex* const Mutex = new UE::FTransactionallySafeMutex();

			AutoRTFM::Testing::Abort([&]
			{
				Mutex->Lock();
				delete Mutex;
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(!Mutex->IsLocked());

			AutoRTFM::Testing::Commit([&]
			{
				Mutex->Lock();
				delete Mutex;
			});
		}
		
		SECTION("MultiThread") // Mutex owned and destructed by another thread
		{
			// This test does not support retries due to coordination with another thread.
			AutoRTFMTestUtils::FScopedRetry NoRetry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

			enum EState
			{
				InitializeThread,
				MutexReady,
				MutexUsed,
				MutexDeleted,
			};

			struct FEvent
			{
				UE_AUTORTFM_ALWAYS_OPEN
				void Signal(EState State)
				{
					{
						std::unique_lock Lock(Mutex);
						CurrentState = State;
					}
					CV.notify_one();
				}

				UE_AUTORTFM_ALWAYS_OPEN
				void Wait(EState State)
				{
					std::unique_lock Lock(Mutex);
					CV.wait(Lock, [this, State] { return CurrentState == State; });
				}
			private:
				EState CurrentState = InitializeThread;
				std::mutex Mutex;
				std::condition_variable CV;
			};
			
			UE::FTransactionallySafeMutex* Mutex = nullptr;
			FEvent Event;

			std::thread Thread([&Mutex, &Event]
			{
				Mutex = new UE::FTransactionallySafeMutex();
				Event.Signal(MutexReady);
				Event.Wait(MutexUsed);
				delete Mutex;
				Event.Signal(MutexDeleted);
			});

			Event.Wait(MutexReady);

			SECTION("Lock, Abort, Destroy")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex->Lock();
					AutoRTFM::AbortTransaction();
				});

				REQUIRE(!Mutex->IsLocked());

				Event.Signal(MutexUsed);
				Event.Wait(MutexDeleted);
			}

			SECTION("Lock, Unlock, Destroy, Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					Mutex->Lock();
					Mutex->Unlock();

					Event.Signal(MutexUsed);
					Event.Wait(MutexDeleted);

					AutoRTFM::AbortTransaction();
				});
			}

			SECTION("Lock, Unlock, Destroy, Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					Mutex->Lock();
					Mutex->Unlock();

					Event.Signal(MutexUsed);
					Event.Wait(MutexDeleted);
				});
			}

			Thread.join();
		}
	}

	SECTION("Lock Within, Unlock Outside")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Lock();
		});

		REQUIRE(Mutex.IsLocked());
		Mutex.Unlock();
		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("TryLock Within, Unlock Outside")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Mutex.TryLock());
		});

		REQUIRE(Mutex.IsLocked());
		Mutex.Unlock();
		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Lock Outside, Unlock Within")
	{
		UE::FTransactionallySafeMutex Mutex = UE::FTransactionallySafeMutex(UE::FAcquireLock());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		});

		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Lock, Unlock, Lock")
	{
		UE::FTransactionallySafeMutex Mutex;

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				Mutex.Unlock();
				Mutex.Lock();
			});

			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Mutex.Lock();
				Mutex.Unlock();
				Mutex.Lock();
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(!Mutex.IsLocked());
		}
	}

	SECTION("TryLock, Unlock, TryLock")
	{
		UE::FTransactionallySafeMutex Mutex;

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.TryLock());
				Mutex.Unlock();
				REQUIRE(Mutex.TryLock());
			});

			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		}
		
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				REQUIRE(Mutex.TryLock());
				Mutex.Unlock();
				REQUIRE(Mutex.TryLock());
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(!Mutex.IsLocked());
		}
	}

	SECTION("Unlock, Lock, Unlock")
	{
		UE::FTransactionallySafeMutex Mutex;
		Mutex.Lock();

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Unlock();
				Mutex.Lock();
				Mutex.Unlock();
			});

			REQUIRE(!Mutex.IsLocked());
		}

		SECTION("Commit")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Mutex.Unlock();
				Mutex.Lock();
				Mutex.Unlock();
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		}
	}

	SECTION("Unlock, TryLock, Unlock")
	{
		UE::FTransactionallySafeMutex Mutex;
		Mutex.Lock();

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Unlock();
				REQUIRE(Mutex.TryLock());
				Mutex.Unlock();
			});

			REQUIRE(!Mutex.IsLocked());
		}

		SECTION("Commit")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Mutex.Unlock();
				REQUIRE(Mutex.TryLock());
				Mutex.Unlock();
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		}
	}

	SECTION("Lock Outside, Unlock Within")
	{
		UE::FTransactionallySafeMutex Mutex = UE::FTransactionallySafeMutex(UE::FAcquireLock());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
		});

		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Lock Outside, Unlock & Lock Within")
	{
		UE::FTransactionallySafeMutex Mutex = UE::FTransactionallySafeMutex(UE::FAcquireLock());

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
			Mutex.Lock();
		});

		REQUIRE(Mutex.IsLocked());
	}

	SECTION("Commit(Lock, Commit(Unlock))")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Unlock();
			});

			REQUIRE(Mutex.IsLocked());
		});

		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Abort(Lock, Commit(Unlock, Lock))")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Abort([&]
		{
			Mutex.Lock();

			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Unlock();
				Mutex.Lock();
			});

			REQUIRE(Mutex.IsLocked());

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(!Mutex.IsLocked());
	}

	SECTION("Contended Lock")
	{
		struct RAIIeroo final
		{
			RAIIeroo()
			{
				State = AutoRTFM::ForTheRuntime::GetRetryTransaction();
				AutoRTFM::ForTheRuntime::SetRetryTransaction(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);
			}

			~RAIIeroo()
			{
				AutoRTFM::ForTheRuntime::SetRetryTransaction(State);
			}

		private:
			AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState State;
		} _;

		SECTION("Contender Parks Transaction")
		{
			UE::FTransactionallySafeMutex Mutex;
			std::atomic_uint Orderer = 0;

			std::thread Contender([&]
			{
				REQUIRE(0 == Orderer);
				Mutex.Lock();
				Orderer += 1; // unblock main thread
				while (1 == Orderer) {} // wait on main thread
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				Mutex.Unlock();
			});

			while (0 == Orderer) {} // wait on contender

			AutoRTFM::Testing::Commit([&]
			{
				REQUIRE(Mutex.IsLocked());
				AutoRTFM::Open([&] { Orderer += 1; }); // unblock contender
				Mutex.Lock();
			});

			REQUIRE(Mutex.IsLocked());
			Mutex.Unlock();
			Contender.join();
		}

		SECTION("Transaction Parks Contender")
		{
			UE::FTransactionallySafeMutex Mutex;
			std::atomic_uint Orderer = 0;

			std::thread Contender([&]
			{
				while (0 == Orderer) {} // wait on main thread
				Mutex.Lock();
			});

			AutoRTFM::Testing::Commit([&]
			{
				Mutex.Lock();
				AutoRTFM::Open([&]
				{
					Orderer += 1; // unblock contender
					std::this_thread::sleep_for(std::chrono::milliseconds(100));
				});
				Mutex.Unlock();
			});

			Contender.join();
			Mutex.Unlock();
		}
	}

	SECTION("In On-Commit")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Lock();

			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.IsLocked());
				Mutex.Unlock();
				REQUIRE(!Mutex.IsLocked());
			});
		});

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.IsLocked());
				Mutex.Unlock();
				REQUIRE(Mutex.IsLocked());
			});
			
			Mutex.Lock();
		});

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Mutex.TryLock());
			REQUIRE(!Mutex.TryLock());

			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.IsLocked());
				Mutex.Unlock();
				REQUIRE(!Mutex.IsLocked());
			});
		});

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.IsLocked());
				Mutex.Unlock();
				REQUIRE(Mutex.IsLocked());
			});
			
			REQUIRE(Mutex.TryLock());
		});

		Mutex.Lock();
		REQUIRE(Mutex.IsLocked());

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.IsLocked());
				Mutex.Lock();
				REQUIRE(Mutex.IsLocked());
			});
			
			Mutex.Unlock();
		});

		REQUIRE(Mutex.IsLocked());

		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Unlock();

			AutoRTFM::OnCommit([&]
			{
				REQUIRE(!Mutex.IsLocked());
				Mutex.Lock();
				REQUIRE(Mutex.IsLocked());
			});
		});

		REQUIRE(Mutex.IsLocked());
		
		AutoRTFM::Testing::Commit([&]
		{
			Mutex.Unlock();

			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.TryLock());
			});
		});

		REQUIRE(Mutex.IsLocked());
		
		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				REQUIRE(Mutex.TryLock());
			});

			Mutex.Unlock();
		});

		REQUIRE(Mutex.IsLocked());
	}

	SECTION("In On-Abort")
	{
		UE::FTransactionallySafeMutex Mutex;

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([&]
			{
				REQUIRE(!Mutex.IsLocked());
			});

			Mutex.Lock();

			AutoRTFM::OnAbort([&]
			{
				REQUIRE(Mutex.IsLocked());
			});

			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([&]
			{
				REQUIRE(!Mutex.IsLocked());
			});
			
			REQUIRE(Mutex.TryLock());

			AutoRTFM::OnAbort([&]
			{
				REQUIRE(Mutex.IsLocked());
			});

			AutoRTFM::AbortTransaction();
		});

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([&]
			{
				REQUIRE(!Mutex.IsLocked());
			});
			
			REQUIRE(Mutex.TryLock());

			AutoRTFM::AbortTransaction();
		});

		Mutex.Lock();
		REQUIRE(Mutex.IsLocked());

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([&]
			{
				REQUIRE(Mutex.IsLocked());
			});
			
			Mutex.Unlock();

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Mutex.IsLocked());

		AutoRTFM::Testing::Abort([&]
		{
			Mutex.Unlock();

			AutoRTFM::OnAbort([&]
			{
				REQUIRE(Mutex.IsLocked());
			});

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Mutex.IsLocked());
		
		AutoRTFM::Testing::Abort([&]
		{
			Mutex.Unlock();

			AutoRTFM::OnAbort([&]
			{
				REQUIRE(!Mutex.TryLock());
			});

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Mutex.IsLocked());
		
		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::OnAbort([&]
			{
				REQUIRE(!Mutex.TryLock());
			});

			Mutex.Unlock();

			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Mutex.IsLocked());
	}

	SECTION("Locked Mutex In Destructed Object")
	{
		struct MyStruct final
		{
			UE::FTransactionallySafeMutex Mutex;

			~MyStruct()
			{
				memset(this, 0, sizeof(MyStruct));
			}
		};

		std::unique_ptr<MyStruct> Mine(new MyStruct);

		AutoRTFM::Testing::Commit([&]
		{
			Mine->Mutex.Lock();
			Mine.reset();
			REQUIRE(!Mine);
		});
	}
}

TEST_CASE("UECore.FTextFormatPatternDefinition")
{
	FTextFormatPatternDefinitionConstPtr Ptr;

	REQUIRE(!Ptr.IsValid());

	AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			Ptr = FTextFormatPatternDefinition::GetDefault().ToSharedPtr();
			AutoRTFM::AbortTransaction();
		});

	REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
	REQUIRE(!Ptr.IsValid());

	Result = AutoRTFM::Transact([&]
		{
			Ptr = FTextFormatPatternDefinition::GetDefault().ToSharedPtr();
		});

	REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
	REQUIRE(Ptr.IsValid());
}

TEST_CASE("UECore.FString")
{
	SECTION("Printf")
	{
		FString String;

		AutoRTFM::Commit([&]
			{
				String = FString::Printf(TEXT("Foo '%s' Bar"), TEXT("Stuff"));
			});

		REQUIRE(String == "Foo 'Stuff' BAR");
	}

	SECTION("Returned From Open")
	{
		SECTION("Copied New")
		{
			FString String;

			AutoRTFM::Commit([&]
				{
					String = AutoRTFM::Open([&]
						{
							return TEXT("WOW");
						});
				});

			REQUIRE(String == "WOW");
		}

		SECTION("Copied Old")
		{
			FString Other = TEXT("WOW");
			FString String;

			AutoRTFM::Commit([&]
				{
					String = AutoRTFM::Open([&]
						{
							return Other;
						});
				});

			REQUIRE(Other == "WOW");
			REQUIRE(String == "WOW");
		}
	}
}

TEST_CASE("UECore.TQueue")
{
	SECTION("SingleThreaded")
	{
		SECTION("Constructor")
		{
			AutoRTFM::Commit([&]
				{
					TQueue<int, EQueueMode::SingleThreaded> Queue;

					AutoRTFM::Open([&]
						{
							REQUIRE(nullptr == Queue.Peek());
						});
				});
		}

		SECTION("Dequeue")
		{
			TQueue<int, EQueueMode::SingleThreaded> Queue;
			REQUIRE(Queue.Enqueue(42));
			REQUIRE(!Queue.IsEmpty());

			int Value = 0;
			bool bSucceeded = false;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					bSucceeded = Queue.Dequeue(Value);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(!bSucceeded);
			REQUIRE(0 == Value);
			REQUIRE(42 == *Queue.Peek());

			Result = AutoRTFM::Transact([&]
				{
					bSucceeded = Queue.Dequeue(Value);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(bSucceeded);
			REQUIRE(42 == Value);
			REQUIRE(Queue.IsEmpty());
		}

		SECTION("Empty")
		{
			TQueue<int, EQueueMode::SingleThreaded> Queue;
			REQUIRE(Queue.Enqueue(42));
			REQUIRE(!Queue.IsEmpty());

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					Queue.Empty();
					AutoRTFM::Open([&] { REQUIRE(Queue.IsEmpty()); });
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(42 == *Queue.Peek());

			Result = AutoRTFM::Transact([&]
				{
					Queue.Empty();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(Queue.IsEmpty());
		}

		SECTION("Enqueue")
		{
			TQueue<int, EQueueMode::SingleThreaded> Queue;

			bool bSucceeded = false;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					bSucceeded = Queue.Enqueue(42);
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(Queue.IsEmpty());
			REQUIRE(!bSucceeded);

			Result = AutoRTFM::Transact([&]
				{
					bSucceeded = Queue.Enqueue(42);
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(42 == *Queue.Peek());
			REQUIRE(bSucceeded);
		}

		SECTION("IsEmpty")
		{
			TQueue<int, EQueueMode::SingleThreaded> Queue;
			REQUIRE(Queue.IsEmpty());

			bool bIsEmpty = false;

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					bIsEmpty = Queue.IsEmpty();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(!bIsEmpty);
			
			Result = AutoRTFM::Transact([&]
				{
					bIsEmpty = Queue.IsEmpty();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(bIsEmpty);

			Queue.Enqueue(42);
			REQUIRE(!Queue.IsEmpty());

			Result = AutoRTFM::Transact([&]
				{
					bIsEmpty = Queue.IsEmpty();
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(bIsEmpty);

			Result = AutoRTFM::Transact([&]
				{
					bIsEmpty = Queue.IsEmpty();
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(!bIsEmpty);
		}

		SECTION("Peek")
		{
			TQueue<int, EQueueMode::SingleThreaded> Queue;
			REQUIRE(Queue.Enqueue(42));

			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
				{
					*Queue.Peek() = 13;
					AutoRTFM::AbortTransaction();
				});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
			REQUIRE(42 == *Queue.Peek());

			Result = AutoRTFM::Transact([&]
				{
					*Queue.Peek() = 13;
				});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
			REQUIRE(13 == *Queue.Peek());
		}

		SECTION("Pop")
		{
			SECTION("Empty")
			{
				TQueue<int, EQueueMode::SingleThreaded> Queue;

				bool bSucceeded = true;

				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
					{
						bSucceeded = Queue.Pop();
						AutoRTFM::AbortTransaction();
					});

				REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
				REQUIRE(bSucceeded);

				Result = AutoRTFM::Transact([&]
					{
						bSucceeded = Queue.Pop();
					});

				REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
				REQUIRE(!bSucceeded);
			}

			SECTION("Non Empty")
			{
				TQueue<int, EQueueMode::SingleThreaded> Queue;
				REQUIRE(Queue.Enqueue(42));

				bool bSucceeded = false;

				AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
					{
						bSucceeded = Queue.Pop();
						AutoRTFM::AbortTransaction();
					});

				REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
				REQUIRE(!bSucceeded);
				REQUIRE(!Queue.IsEmpty());

				Result = AutoRTFM::Transact([&]
					{
						bSucceeded = Queue.Pop();
					});

				REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
				REQUIRE(bSucceeded);
				REQUIRE(Queue.IsEmpty());
			}
		}
	}
}

TEST_CASE("UECore.FConfigFile")
{
	SECTION("Empty")
	{
		FConfigFile Config;

		Config.FindOrAddConfigSection(TEXT("WOW"));

		REQUIRE(!Config.IsEmpty());
	
		AutoRTFM::Commit([&]
			{
				Config.Empty();
			});
		
		REQUIRE(Config.IsEmpty());
	}
}

TEST_CASE("UECore.PropertyBag")
{
	UPropertyBag* const Bag = NewObject<UPropertyBag>();

	UScriptStruct* const SS = static_cast<UScriptStruct*>(Bag);

	SS->PrepareCppStructOps();

	char Data[128];

	AutoRTFM::Testing::Abort([&]
	{
		SS->InitializeStruct(Data);
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		SS->InitializeStruct(Data);
	});

	AutoRTFM::Testing::Abort([&]
	{
		SS->DestroyStruct(Data);
		AutoRTFM::AbortTransaction();
	});

	AutoRTFM::Testing::Commit([&]
	{
		SS->DestroyStruct(Data);
	});
}

TEST_CASE("UECore.FAssetDataTagMapSharedView")
{
	SECTION("Loose")
	{
		FAssetDataTagMap Loose;
		Loose.Add(FName("cat"), FString("meow"));
		Loose.Add(FName("dog"), FString("woof"));
		SECTION("Copy FAssetDataTagMapSharedView from open")
		{
			FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMapSharedView View{Original};
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMapSharedView View{Original};
					AutoRTFM::AbortTransaction();
				});
			}
			REQUIRE(Original.Contains(FName("cat")));
			REQUIRE(Original.Contains(FName("dog")));
		}
		SECTION("Copy FAssetDataTagMapSharedView from closed")
		{
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{Original};
					REQUIRE(View.Contains(FName("cat")));
					REQUIRE(View.Contains(FName("dog")));
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{Original};
					AutoRTFM::AbortTransaction();
				});
			}
		}
		SECTION("Move FAssetDataTagMapSharedView from open")
		{
			FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMapSharedView View{MoveTemp(Original)};
					REQUIRE(View.Contains(FName("cat")));
					REQUIRE(View.Contains(FName("dog")));
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMapSharedView View{MoveTemp(Original)};
					AutoRTFM::AbortTransaction();
				});
				REQUIRE(Original.Contains(FName("cat")));
				REQUIRE(Original.Contains(FName("dog")));
			}
		}
		SECTION("Move FAssetDataTagMapSharedView from closed")
		{
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{MoveTemp(Original)};
					REQUIRE(View.Contains(FName("cat")));
					REQUIRE(View.Contains(FName("dog")));
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMapSharedView Original{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{MoveTemp(Original)};
					AutoRTFM::AbortTransaction();
				});
			}
		}
		SECTION("Move FAssetDataTagMap from open")
		{
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMapSharedView View{MoveTemp(Loose)};
					REQUIRE(View.Contains(FName("cat")));
					REQUIRE(View.Contains(FName("dog")));
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMapSharedView View{MoveTemp(Loose)};
					AutoRTFM::AbortTransaction();
				});
			}
		}
		SECTION("Move FAssetDataTagMap from closed")
		{
			SECTION("Commit")
			{
				AutoRTFM::Testing::Commit([&]
				{
					FAssetDataTagMap ClosedLoose{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{MoveTemp(ClosedLoose)};
					REQUIRE(View.Contains(FName("cat")));
					REQUIRE(View.Contains(FName("dog")));
				});
			}
			SECTION("Abort")
			{
				AutoRTFM::Testing::Abort([&]
				{
					FAssetDataTagMap ClosedLoose{MoveTemp(Loose)};
					FAssetDataTagMapSharedView View{MoveTemp(ClosedLoose)};
					AutoRTFM::AbortTransaction();
				});
			}
		}
	}
}

TEST_CASE("UECore.UE_LOGFMT")
{
	SECTION("Commit")
	{
		AutoRTFM::Testing::Commit([&]
		{
			UE_LOGFMT(LogAutoRTFM_UECoreTests, Log, "{Animal} says {Sound}", TEXT("Cat"), TEXT("meow!"));
		});
	}
	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			UE_LOGFMT(LogAutoRTFM_UECoreTests, Log, "{Animal} says {Sound}", TEXT("Cat"), TEXT("meow!"));
			AutoRTFM::AbortTransaction();
		});
	}
}

TEST_CASE("UECore.AsyncLoading")
{
	SECTION("LoadPackageAsync")
	{
		int32 RequestId = -1;

		AutoRTFM::Testing::Commit([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name);
		});

		FlushAsyncLoading(RequestId);
	}

	SECTION("FlushAsyncLoading")
	{
		FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
		int32 RequestId = LoadPackageAsync(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestId);
		});
	}

	SECTION("CompletionDelegate is called closed")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { REQUIRE(AutoRTFM::IsClosed()); });
			int RequestId = LoadPackageAsync(Name, CompletionDelegate);
			FlushAsyncLoading(RequestId);
			AutoRTFM::AbortTransaction();
		});
	}
	
	SECTION("CompletionDelegate aborts")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { AutoRTFM::AbortTransaction(); });
			int RequestId = LoadPackageAsync(Name, CompletionDelegate);
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate is called closed")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { REQUIRE(AutoRTFM::IsClosed()); });
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			AutoRTFM::AbortTransaction();
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate aborts")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { AutoRTFM::AbortTransaction(); });
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate creates UObject")
	{
		UMyAutoRTFMTestObject* OpenObject = nullptr;
		UMyAutoRTFMTestObject* ClosedObject = nullptr;

		AutoRTFM::Testing::Abort([&]
		{
			ClosedObject = NewObject<UMyAutoRTFMTestObject>();
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				OpenObject = NewObject<UMyAutoRTFMTestObject>();
				AutoRTFM::AbortTransaction();
			});
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});

		REQUIRE(nullptr == ClosedObject);
		REQUIRE(nullptr == OpenObject);
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate calls another LoadPackageAsync")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				int RequestId = LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
				AutoRTFM::AbortTransaction();
			});
			int RequestId = LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}

	SECTION("Multiple retries because of multiple loads with commit")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		int NumCompletionCallbacks = 0;
		AutoRTFM::Testing::Commit([&]
		{
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) 
			{
				// Do this open so we can check how many retries occurred.
				AutoRTFM::Open([&] { NumCompletionCallbacks++; });
			});

			TArray<int32> RequestIds;
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));

			FlushAsyncLoading(RequestIds);
			REQUIRE(6 == NumCompletionCallbacks);
		});
	}

	SECTION("Multiple retries because of multiple loads with abort")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		int NumCompletionCallbacks = 0;
		AutoRTFM::Testing::Abort([&]
		{
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) 
			{
				// Do this open so we can check how many retries occurred.
				AutoRTFM::Open([&] { NumCompletionCallbacks++; });
			});

			TArray<int32> RequestIds;
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));

			FlushAsyncLoading(RequestIds);
			REQUIRE(6 == NumCompletionCallbacks);

			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("Stack Local Linker Instancing Context")
	{
		int32 RequestId = -1;

		AutoRTFM::Testing::Commit([&]
		{
			FLinkerInstancingContext Context;
			FLoadPackageAsyncOptionalParams Params;
			Params.InstancingContext = &Context;
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name, MoveTemp(Params));
		});

		FlushAsyncLoading(RequestId);
	}
}

TEST_CASE("UECore.CoreRedirects")
{
	FCoreRedirects::Initialize();

	FCoreRedirectObjectName From(NAME_None, NAME_None, TEXT("/A/B/C"));
	FCoreRedirectObjectName To(NAME_None, NAME_None, TEXT("/X/Y/Z"));

	// Returns a new TArray, so that we test for calling with a TArrayView that points to a temporary TArray.
	// See FORT-823809
	auto Redirects = [From, To]
	{
		TArray<FCoreRedirect> List;
		List.Emplace(ECoreRedirectFlags::Type_Package, From, To);
		return List;
	};

	SECTION("Basic Assumptions")
	{
		FCoreRedirects::AddRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
		REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == To);
		FCoreRedirects::RemoveRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
		REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == From);
	}

	SECTION("AddRedirectList")
	{
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				FCoreRedirects::AddRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
			});
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == To);
			FCoreRedirects::RemoveRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == From);
		}
		
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				FCoreRedirects::AddRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
				AutoRTFM::AbortTransaction();
			});
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == From);
		}
	}
	
	SECTION("RemoveRedirectList")
	{
		FCoreRedirects::AddRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
		
		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				FCoreRedirects::RemoveRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
			});
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == From);
		}
		
		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				FCoreRedirects::RemoveRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
				AutoRTFM::AbortTransaction();
			});
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == To);
			FCoreRedirects::RemoveRedirectList(Redirects(), TEXT("AutoRTFMTests.UECore.CoreRedirects"));
			REQUIRE(FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, From) == From);
		}
	}
}

TEST_CASE("UECore.PackageName")
{
	AutoRTFM::Testing::Commit([&]
	{
		FPackagePath Path = FPackagePath::FromLocalPath(FString("/Fake/Package/Path.lol"));
		REQUIRE(FPackageName::EPackageLocationFilter::None == FPackageName::DoesPackageExistEx(Path, FPackageName::EPackageLocationFilter::IoDispatcher));
	});
}

TEST_CASE("UECore.ConsoleManager")
{
	IConsoleManager& Manager = IConsoleManager::Get();
	float Thing = 42.0f;
	IConsoleVariable* const Variable = Manager.RegisterConsoleVariableRef(TEXT("WOWWEE"), Thing, TEXT("Halp!"));

	AutoRTFM::Testing::Commit([&]
	{
		Variable->Set(13.0f);
	});

	REQUIRE(Thing == 13.0f);
}

namespace {

class FakeFileHandle : public IFileHandle
{
public:
	bool SeekFromEnd(int64 NewPositionRelativeToEnd = 0) override				{ unimplemented(); return false; }
	bool ReadAt(uint8* Destination, int64 BytesToRead, int64 Offset) override	{ unimplemented(); return false; }
	bool Write(const uint8* Source, int64 BytesToWrite) override				{ unimplemented(); return false; }
	bool Truncate(int64 NewSize) override										{ unimplemented(); return false; }
	bool Flush(const bool bFullFlush = false) override							{ return true; }
	void ShrinkBuffers() override												{}
	
	int64 Tell() override
	{ 
		return Cursor; 
	}

	int64 Size() override
	{ 
		return strlen(Data); 
	}

	bool Seek(int64 NewPosition) override
	{
		check(NewPosition >= 0);
		check(NewPosition <= Size());
		Cursor = NewPosition;
		return true;
	}

	bool Read(uint8* Destination, int64 BytesToRead) override
	{
		check(BytesToRead <= Size() - Cursor);
		const uint8* DataPtr = reinterpret_cast<const uint8*>(Data);
		memcpy(Destination, DataPtr + Cursor, BytesToRead);
		return true;
	}

	const char* const Data = "File Loaded";
	int64 Cursor = 0;
};

class FakePlatformFile : public IPlatformFile
{
public:
	FakePlatformFile() {}

	bool Initialize(IPlatformFile* Inner, const TCHAR* CmdLine) override                                  { unimplemented(); return false; }
	IPlatformFile* GetLowerLevel() override                                                               { unimplemented(); return nullptr; }
	void SetLowerLevel(IPlatformFile* NewLowerLevel) override                                             { unimplemented(); }
	bool FileExists(const TCHAR* Filename) override                                                       { unimplemented(); return false; }
	int64 FileSize(const TCHAR* Filename) override                                                        { unimplemented(); return 0; }
	bool DeleteFile(const TCHAR* Filename) override                                                       { unimplemented(); return false; }
	bool IsReadOnly(const TCHAR* Filename) override                                                       { unimplemented(); return false; }
	bool MoveFile(const TCHAR* To, const TCHAR* From) override                                            { unimplemented(); return false; }
	bool SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue) override                              { unimplemented(); return false; }
	FDateTime GetTimeStamp(const TCHAR* Filename) override                                                { unimplemented(); return FDateTime{}; }
	void SetTimeStamp(const TCHAR* Filename, FDateTime DateTime) override                                 { unimplemented(); }
	FDateTime GetAccessTimeStamp(const TCHAR* Filename) override                                          { unimplemented(); return FDateTime{}; }
	FString GetFilenameOnDisk(const TCHAR* Filename) override                                             { unimplemented(); return FString{}; }
	IFileHandle* OpenWrite(const TCHAR* Filename, bool bAppend = false, bool bAllowRead = false) override { unimplemented(); return nullptr; }
	bool DirectoryExists(const TCHAR* Directory) override                                                 { unimplemented(); return false; }
	bool CreateDirectory(const TCHAR* Directory) override                                                 { unimplemented(); return false; }
	bool DeleteDirectory(const TCHAR* Directory) override                                                 { unimplemented(); return false; }
	FFileStatData GetStatData(const TCHAR* FilenameOrDirectory) override                                  { unimplemented(); return FFileStatData{}; }
	bool IterateDirectory(const TCHAR* Directory, FDirectoryVisitor& Visitor) override                    { unimplemented(); return false; }
	bool IterateDirectoryStat(const TCHAR* Directory, FDirectoryStatVisitor& Visitor) override            { unimplemented(); return false; }

	const TCHAR* GetName() const override 
	{
		return TEXT("FakePlatformFile");
	}

	IFileHandle* OpenRead(const TCHAR* Filename, bool bAllowWrite = false) override
	{
		check(FString(Filename) == TEXT("FakePlatformFile"));
		check(!bAllowWrite);
		return new FakeFileHandle;
	}
};

}

TEST_CASE("UECore.LoadFileToString.IPlatformFile")
{
	FString FileData = TEXT("Nothing Happened");
	FakePlatformFile FakeFile;

	SECTION("Abort")
	{
		AutoRTFM::Testing::Abort([&]
		{
			REQUIRE(FFileHelper::LoadFileToString(FileData, &FakeFile, TEXT("FakePlatformFile")));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(FileData == TEXT("Nothing Happened"));
	}

	SECTION("Commit")
	{
		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(FFileHelper::LoadFileToString(FileData, &FakeFile, TEXT("FakePlatformFile")));
		});

		REQUIRE(FileData == TEXT("File Loaded"));
	}
}

TEST_CASE("UECore.GetCurrentProcessId")
{
	const uint32 Outer = FPlatformProcess::GetCurrentProcessId();
	AutoRTFM::Testing::Commit([&]
	{
		REQUIRE(Outer == FPlatformProcess::GetCurrentProcessId());
	});
}

TEST_CASE("UECore.ParallelFor")
{
	const int32 Parallelism = 2;
	FTransactionallySafeMutex Mutex;
	int32 Count = 0;

	AutoRTFM::Testing::Commit([&]
	{
		ParallelFor(Parallelism, [&](int32 ThreadId)
		{
			UE::TScopeLock _(Mutex);
			Count += 1;
		});
	});

	REQUIRE(Count == Parallelism);
}