// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Transactional tests for UE::PackageName::FMountPoint, exercised through the public
// FPackageName / IMountPoint API.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "Misc/MountPoint.h"
#include "Misc/PackageName.h"
#include "Templates/RefCounting.h"

namespace
{

// Paths unique to these tests so that we cannot collide with real mount points.
const TCHAR* MountPointTestRootPath = TEXT("/AutoRTFMMountPointTest/");
const TCHAR* MountPointTestContentPath = TEXT("../../../AutoRTFMTests/MountPointTest/Content/");

} // namespace

TEST_CASE("MountPoint.TransactionalReferences")
{
	using namespace UE::PackageName;

	// The test path must not be mounted or allocated when the test starts.
	REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));

	SECTION("Find inside a transaction")
	{
		TRefCountPtr<IMountPoint> Mount =
			FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
		REQUIRE(Mount.IsValid());
		REQUIRE(Mount->IsMounted());

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				// Finding takes a reference in closed code; releasing it at the end of this scope
				// is deferred until the transaction commits.
				TRefCountPtr<IMountPoint> Found =
					FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath);
				REQUIRE(Found == Mount);
			});
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				// The reference taken by the find must be returned by the abort.
				TRefCountPtr<IMountPoint> Found =
					FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath);
				AutoRTFM::AbortTransaction();
			});
		}

		// The transaction must not have leaked or dropped references: unmounting and then
		// releasing our reference deallocates the MountPoint.
		REQUIRE(Mount->IsMounted());
		FPackageName::UnRegisterMountPoint(Mount);
		REQUIRE(!Mount->IsMounted());
		Mount = nullptr;
		REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
	}

	SECTION("Release the last external reference inside a transaction")
	{
		TRefCountPtr<IMountPoint> Mount =
			FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
		REQUIRE(Mount.IsValid());

		// Unmount. The MountPoint remains allocated and findable while we hold a reference to it.
		FPackageName::UnRegisterMountPoint(Mount);
		REQUIRE(!Mount->IsMounted());
		REQUIRE(FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath) == Mount);

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Mount = nullptr;
			});

			// The deferred release ran on commit; the MountPoint unregistered and deleted itself.
			REQUIRE(!Mount.IsValid());
			REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Mount = nullptr;
				AutoRTFM::AbortTransaction();
			});

			// The abort rolled back the release; the MountPoint is still alive and findable.
			REQUIRE(Mount.IsValid());
			REQUIRE(!Mount->IsMounted());
			REQUIRE(FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath) == Mount);

			// Releasing the reference outside of a transaction deallocates immediately.
			Mount = nullptr;
			REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
		}
	}

	SECTION("A mounted MountPoint stays alive when external references are released in a transaction")
	{
		TRefCountPtr<IMountPoint> Mount =
			FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
		REQUIRE(Mount.IsValid());

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				Mount = nullptr;
			});
			REQUIRE(!Mount.IsValid());
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				Mount = nullptr;
				AutoRTFM::AbortTransaction();
			});
			REQUIRE(Mount.IsValid());
			Mount = nullptr;
		}

		// While mounted the MountPoint holds an internal reference, so it must still be
		// registered even though no external references remain.
		TRefCountPtr<IMountPoint> Found =
			FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath);
		REQUIRE(Found.IsValid());
		REQUIRE(Found->IsMounted());

		// Cleanup: unmount and release the final reference.
		FPackageName::UnRegisterMountPoint(Found);
		Found = nullptr;
		REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
	}
}

// Registering and unregistering broadcasts FPackageName::OnContentPathMounted /
// OnContentPathDismounted from within the transaction, so every subscriber to those delegates in
// this test program must be transactionally safe. The mount containers themselves are guarded by a
// transactionally-safe lock, and FPackageLocalizationCache (subscribed whenever the localized
// package cache is initialized, e.g. in the AutoRTFMTestsWithICU target) uses
// FTransactionallySafeCriticalSection for its handlers.
TEST_CASE("MountPoint.TransactionalRegistration")
{
	using namespace UE::PackageName;

	// The test path must not be mounted or allocated when the test starts.
	REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));

	SECTION("RegisterMountPoint")
	{
		SECTION("Commit")
		{
			TRefCountPtr<IMountPoint> Mount;
			AutoRTFM::Testing::Commit([&]
			{
				Mount = FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
			});

			REQUIRE(Mount.IsValid());
			REQUIRE(Mount->IsMounted());
			REQUIRE(FPackageName::MountPointExists(MountPointTestRootPath));

			// Cleanup.
			FPackageName::UnRegisterMountPoint(Mount);
			Mount = nullptr;
			REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				TRefCountPtr<IMountPoint> Mount =
					FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
				AutoRTFM::AbortTransaction();
			});

			// The registration was rolled back and the newly created MountPoint was reclaimed.
			REQUIRE(!FPackageName::MountPointExists(MountPointTestRootPath));
			REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
		}
	}

	SECTION("UnRegisterMountPoint")
	{
		TRefCountPtr<IMountPoint> Mount =
			FPackageName::RegisterMountPoint(MountPointTestRootPath, MountPointTestContentPath);
		REQUIRE(Mount.IsValid());
		REQUIRE(Mount->IsMounted());

		SECTION("Commit")
		{
			AutoRTFM::Testing::Commit([&]
			{
				FPackageName::UnRegisterMountPoint(Mount);
			});

			REQUIRE(!Mount->IsMounted());
			REQUIRE(!FPackageName::MountPointExists(MountPointTestRootPath));
		}

		SECTION("Abort")
		{
			AutoRTFM::Testing::Abort([&]
			{
				FPackageName::UnRegisterMountPoint(Mount);
				AutoRTFM::AbortTransaction();
			});

			// The unmount was rolled back; the MountPoint is still mounted.
			REQUIRE(Mount->IsMounted());
			REQUIRE(FPackageName::MountPointExists(MountPointTestRootPath));
		}

		// Cleanup.
		if (Mount->IsMounted())
		{
			FPackageName::UnRegisterMountPoint(Mount);
		}
		Mount = nullptr;
		REQUIRE(!FPackageName::FindMountPointByRootPackageName(MountPointTestRootPath));
	}
}
