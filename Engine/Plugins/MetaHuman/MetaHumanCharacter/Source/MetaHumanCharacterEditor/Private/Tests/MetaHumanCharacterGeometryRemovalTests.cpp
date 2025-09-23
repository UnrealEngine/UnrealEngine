// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanCharacterGeometryRemoval.h"

#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanHiddenFaceMapTest, 
	"MetaHuman.Creator.Pipeline.HiddenFaceMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanHiddenFaceMapTest::RunTest(const FString& InParams)
{
	constexpr uint8 KeepValue = MAX_uint8;
	constexpr uint8 StripValue = 0;

	UTexture2D* DestinationMap = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);

	TArray<TNotNull<UTexture2D*>> SourceMaps;
	
	UTexture2D* SourceA = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	SourceMaps.Add(SourceA);
	UTexture2D* SourceB = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
	SourceMaps.Add(SourceB);

	// Initialize SourceA to a 1x1 texture with KeepValue
	{
		SourceA->Source.Init(
			1,
			1,
			1,
			1,
			ETextureSourceFormat::TSF_G8);

		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadWrite, &SourceA->Source, 0);
		check(Lock.GetDataSize() == 1);

		uint8* Pixels = static_cast<uint8*>(Lock.GetMutableData());
		Pixels[0] = KeepValue;
	}

	// Initialize SourceB to a 1x1 texture with KeepValue
	{
		SourceB->Source.Init(
			1,
			1,
			1,
			1,
			ETextureSourceFormat::TSF_G8);

		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadWrite, &SourceB->Source, 0);

		uint8* Pixels = static_cast<uint8*>(Lock.GetMutableData());
		Pixels[0] = KeepValue;
	}

	FText FailureReason;
	const bool bResult1 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMapsToTexture(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("Two 1x1 maps can be combined", bResult1);
	UTEST_TRUE("Two 1x1 maps produce a 1x1 map", DestinationMap->Source.GetSizeX() == 1 && DestinationMap->Source.GetSizeY() == 1);

	{
		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadOnly, &DestinationMap->Source, 0);

		const uint8* Pixels = static_cast<const uint8*>(Lock.GetRawData());
		UTEST_EQUAL("Destination pixel is set to keep if two source pixels are set to keep", Pixels[0], KeepValue);
	}

	// Write StripValue to SourceA
	{
		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadWrite, &SourceA->Source, 0);

		uint8* Pixels = static_cast<uint8*>(Lock.GetMutableData());
		Pixels[0] = StripValue;
	}

	const bool bResult2 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMapsToTexture(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("Two 1x1 maps can be combined a second time", bResult2);

	{
		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadOnly, &DestinationMap->Source, 0);

		const uint8* Pixels = static_cast<const uint8*>(Lock.GetRawData());
		UTEST_EQUAL("Destination pixel is set to strip if at least one source pixel is set to strip", Pixels[0], StripValue);
	}

	// Initialize SourceA to a 1x2 texture with multiple values
	{
		SourceA->Source.Init(
			1,
			2,
			1,
			1,
			ETextureSourceFormat::TSF_G8);

		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadWrite, &SourceA->Source, 0);
		check(Lock.GetDataSize() == 2);

		uint8* Pixels = static_cast<uint8*>(Lock.GetMutableData());
		Pixels[0] = KeepValue;
		Pixels[1] = StripValue;
	}

	const bool bResult3 = UE::MetaHuman::GeometryRemoval::TryCombineHiddenFaceMapsToTexture(SourceMaps, DestinationMap, FailureReason);
	UTEST_TRUE("A 1x1 and a 1x2 map can be combined", bResult3);
	UTEST_TRUE("A 1x1 and a 1x2 map produce a 1x2 map", DestinationMap->Source.GetSizeX() == 1 && DestinationMap->Source.GetSizeY() == 2);

	{
		FTextureSource::FMipLock Lock(FTextureSource::ELockState::ReadOnly, &DestinationMap->Source, 0);
		check(Lock.GetDataSize() == 2);

		const uint8* Pixels = static_cast<const uint8*>(Lock.GetRawData());
		UTEST_EQUAL("Destination pixel set correctly (keep) when one source map pixel covers multiple destination pixels", Pixels[0], KeepValue);
		UTEST_EQUAL("Destination pixel set correctly (strip) when one source map pixel covers multiple destination pixels", Pixels[1], StripValue);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
