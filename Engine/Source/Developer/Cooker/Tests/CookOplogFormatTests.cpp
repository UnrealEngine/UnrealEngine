// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * Tests that the C++ classes of the OplogFormat module save and load the samples in OplogFormatSamples.inl.
 *
 * To run, from the root directory of the workspace:
 *   Engine\Build\BatchFiles\RunUBT.bat Cooker Win64 Development -Mode=Test
 *   Engine\Binaries\Win64\CookerTests.exe "Cooker::OplogFormat::*"
 * Without the filter argument, CookerTests.exe runs every test of the Cooker module.
 */

#if WITH_LOW_LEVEL_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "IO/IoHash.h"
#include "Logging/LogMacros.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/StringBuilder.h"
#include "OplogFormat/OplogAttachmentGenerated.h"
#include "OplogFormat/OplogAttachmentGenerator.h"
#include "OplogFormat/OplogKeyGenerators.h"
#include "OplogFormat/OplogKeyReferencedUncookable.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryValidation.h"
#include "String/BytesToHex.h"
#include "String/HexToBytes.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"
#include "UObject/NameTypes.h"

namespace UE::Cook::Tests
{

/** A line of OplogFormatSamples.inl. */
struct FOplogFormatSample
{
	FUtf8StringView ClassName;
	FUtf8StringView Hex;
};

// The bytes that the tests of the C# implementation of each class check against as well; see the comment in the file.
namespace OplogFormatSamples
{
#define OPLOGFORMAT_SAMPLE(ClassName, Hex) constexpr FOplogFormatSample ClassName{ UTF8TEXTVIEW(#ClassName), UTF8TEXTVIEW(Hex) };
#include "OplogFormat/OplogFormatSamples.inl"
#undef OPLOGFORMAT_SAMPLE
}

/** Checks that Value saves as the bytes of Sample, and returns what loading those bytes gives. */
template <typename FormatType>
static FormatType SaveAndLoadSample(const FormatType& Value, const FOplogFormatSample& Sample)
{
	const FSharedBuffer Saved = Value.SaveToObject().GetBuffer().ToShared();
	TUtf8StringBuilder<512> SavedHex;
	UE::String::BytesToHexLower(
		MakeArrayView(static_cast<const uint8*>(Saved.GetData()), IntCastChecked<int32>(Saved.GetSize())), SavedHex);
	if (SavedHex.ToView() != Sample.Hex)
	{
		// Catch wraps long strings, so log the line in the form that OplogFormatSamples.inl takes.
		UE_LOGF(LogTemp, Display, "The C++ implementation saves OPLOGFORMAT_SAMPLE(%s, \"%s\")",
			*WriteToUtf8String<64>(Sample.ClassName), *SavedHex);
	}
	CHECK(SavedHex.ToView() == Sample.Hex);

	TArray<uint8> SampleBytes;
	SampleBytes.SetNumUninitialized(Sample.Hex.Len() / 2);
	UE::String::HexToBytes(Sample.Hex, SampleBytes.GetData());
	REQUIRE(ValidateCompactBinary(MakeMemoryView(SampleBytes), ECbValidateMode::All) == ECbValidateError::None);
	FormatType Loaded;
	CHECK(Loaded.TryLoad(FCbObjectView(SampleBytes.GetData())));
	return Loaded;
}

// The samples are the same ones that OplogFormatSampleTests.cs constructs.

TEST_CASE("Cooker::OplogFormat::AttachmentGeneratedSample", "[Cooker]")
{
	FOplogAttachmentGenerated Sample;
	Sample.PackageSavedHash = FIoHash(UTF8TEXTVIEW("000102030405060708090a0b0c0d0e0f10111213"));
	// No ImportedClasses: an empty array.
	Sample.bIsMap = true;

	const FOplogAttachmentGenerated Loaded = SaveAndLoadSample(Sample, OplogFormatSamples::OplogAttachmentGenerated);
	CHECK(Loaded.PackageSavedHash == Sample.PackageSavedHash);
	CHECK(Loaded.ImportedClasses == Sample.ImportedClasses);
	CHECK(Loaded.bIsMap == Sample.bIsMap);
}

TEST_CASE("Cooker::OplogFormat::AttachmentGeneratorSample", "[Cooker]")
{
	FOplogAttachmentGenerator Sample;
	Sample.GeneratedPackages.Add(FName(TEXTVIEW("/Game/Maps/GeneratorA/_Generated_/CellA")));
	Sample.GeneratedPackages.Add(FName(TEXTVIEW("/Game/Maps/GeneratorA/_Generated_/CellB")));

	const FOplogAttachmentGenerator Loaded = SaveAndLoadSample(Sample, OplogFormatSamples::OplogAttachmentGenerator);
	CHECK(Loaded.GeneratedPackages == Sample.GeneratedPackages);
}

TEST_CASE("Cooker::OplogFormat::KeyGeneratorsSample", "[Cooker]")
{
	FOplogKeyGenerators Sample;
	Sample.Generators.Add(FName(TEXTVIEW("/Game/Maps/GeneratorA")));
	Sample.Generators.Add(FName(TEXTVIEW("/Game/Maps/GeneratorB")));

	const FOplogKeyGenerators Loaded = SaveAndLoadSample(Sample, OplogFormatSamples::OplogKeyGenerators);
	CHECK(Loaded.Generators == Sample.Generators);
}

TEST_CASE("Cooker::OplogFormat::KeyReferencedUncookableSample", "[Cooker]")
{
	FOplogKeyReferencedUncookable Sample;
	// A single package: an array of one element.
	Sample.UncookablePackages.Add(FName(TEXTVIEW("/Game/Editor/UncookableA")));

	const FOplogKeyReferencedUncookable Loaded =
		SaveAndLoadSample(Sample, OplogFormatSamples::OplogKeyReferencedUncookable);
	CHECK(Loaded.UncookablePackages == Sample.UncookablePackages);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
