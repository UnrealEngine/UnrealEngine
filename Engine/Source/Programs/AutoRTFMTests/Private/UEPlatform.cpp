// Copyright Epic Games, Inc. All Rights Reserved.

#include "Catch2Includes.h"
#include "AutoRTFM/AutoRTFM.h"
#include "HAL/PlatformMisc.h"
#include "Utils.h"

TEST_CASE("FPlatformMisc.CreateGUID")
{
	AUTORTFM_SCOPED_SET_ENSURE_ON_ABORT_BY_LANGUAGE(true);

	SECTION("Commit")
	{
		FGuid Guid;
		SECTION("GuidOutsideTransactionStack")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FPlatformMisc::CreateGuid(Guid);
			});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		}

		SECTION("GuidInsideTransactionStack")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FGuid InnerGuid;
				FPlatformMisc::CreateGuid(InnerGuid);
				AutoRTFM::Open([&]{ Guid = InnerGuid; });
			});

			REQUIRE(AutoRTFM::ETransactionResult::Committed == Result);
		}

		REQUIRE(Guid != FGuid());
	}

	SECTION("Abort")
	{
		FGuid Guid;
		SECTION("GuidOutsideTransactionStack")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FPlatformMisc::CreateGuid(Guid);
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		}

		SECTION("GuidInsideTransactionStack")
		{
			AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				FGuid InnerGuid;
				FPlatformMisc::CreateGuid(InnerGuid);
				Guid = InnerGuid;
				AutoRTFM::AbortTransaction();
			});

			REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		}

		REQUIRE(Guid == FGuid());
	}
}
