// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "AutoRTFM/OpenWrapper.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"

TEST_CASE("OpenWrapper")
{
	struct FObject
	{
		FObject()
		{
			REQUIRE(!AutoRTFM::IsClosed());
		}
		FObject(int)
		{
			REQUIRE(!AutoRTFM::IsClosed());
		}
		FObject(const FObject&)
		{
			REQUIRE(!AutoRTFM::IsClosed());
		}
		FObject(FObject&&)
		{
			REQUIRE(!AutoRTFM::IsClosed());
		}
		FObject& operator=(const FObject&)
		{
			REQUIRE(!AutoRTFM::IsClosed());
			return *this;
		}
		FObject& operator=(FObject&&)
		{
			REQUIRE(!AutoRTFM::IsClosed());
			return *this;
		}
		~FObject()
		{
			REQUIRE(!AutoRTFM::IsClosed());
		}
	};

	FObject Object;
	AutoRTFM::Testing::Commit([&]
	{
		AutoRTFM::TOpenWrapper<FObject> WrapperA;
		AutoRTFM::TOpenWrapper WrapperB{Object};
		AutoRTFM::TOpenWrapper WrapperC{42};
		AutoRTFM::TOpenWrapper WrapperD{std::move(WrapperA)};
		AutoRTFM::TOpenWrapper WrapperE = WrapperA;
		AutoRTFM::TOpenWrapper WrapperF = std::move(WrapperA);
	});
}
