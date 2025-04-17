// Copyright Epic Games, Inc. All Rights Reserved.

#include "OpenTrackIOTestHelpers.h"

#if WITH_EDITOR

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

#include "LiveLinkOpenTrackIOParser.h"
#include "LiveLinkOpenTrackIOTypes.h"
	#include "LiveLinkOpenTrackIODatagram.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::OpenTrackIO::Tests
{

BEGIN_DEFINE_SPEC(FOpenTrackIOReaderTests,
	TEXT("Editor.LiveLinkOpenTrackIO.ReaderTests"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	const TArray<FString> Tests = {
		TEXT("FullStaticOpenTrack"),
		TEXT("RecommendedDynamicExample"),
		TEXT("CompleteStaticExample")
	};

	struct FOTIO_DataValidation
	{
		uint16 SequenceNumber;
		uint16 Checksum;
	};

	const TArray<FOTIO_DataValidation> CborValidationData = []() -> TArray<FOTIO_DataValidation> {
		return { {.SequenceNumber =  2,
					 .Checksum = 0x4532},
				 {.SequenceNumber =  3,
					 .Checksum = 0xDFC0},
				 {.SequenceNumber =  4,
				     .Checksum = 0xDCA4},
				 {.SequenceNumber =  5,
				     .Checksum = 0xCD54},
				 {.SequenceNumber =  6,
				     .Checksum = 0xCEB},
				 {.SequenceNumber =  7,
				     .Checksum = 0x647},
				 {.SequenceNumber =  8,
				     .Checksum = 0xE29D}};
	}();
	const TArray<FOTIO_DataValidation> JsonValidationData = []() -> TArray<FOTIO_DataValidation> {
		return { 
			{.SequenceNumber = 2,
			 .Checksum =  0xB728},
			{.SequenceNumber = 3,
			 .Checksum =  0x8308},
			{.SequenceNumber = 4,
			 .Checksum =  0x239},
			{.SequenceNumber = 5,
			 .Checksum =  0xCE19},
			{.SequenceNumber = 6,
			 .Checksum =  0x4D4A},
			{.SequenceNumber = 7,
			 .Checksum =  0x192A},
			{.SequenceNumber = 8,
			 .Checksum =  0x985B},
			{.SequenceNumber = 9,
			 .Checksum =  0x643B},
			{.SequenceNumber = 10,
			 .Checksum =  0xE36C},
			{.SequenceNumber = 11,
			.Checksum =  0x9793}};
	}();
END_DEFINE_SPEC(FOpenTrackIOReaderTests)

void FOpenTrackIOReaderTests::Define()
{
	using namespace UE::OpenTrackIO::Tests;

	BeforeEach([this] {
		// Nothing right now. 
	});
	Describe("CanonicalCases", [this] {
		It("Parses JSON", [this] {	
			for (const FString& TestName : Tests)
			{
				FString JsonTestName = TestName + TEXT(".json");
				FString FullPath = GetSampleFile(TestName + TEXT(".json"));

				FString JsonBlob;
				if (TestTrue("Parsed JSON -> " + JsonTestName, FFileHelper::LoadFileToString(JsonBlob, *FullPath)))
				{
					TOptional<FLiveLinkOpenTrackIOData> Data = UE::OpenTrackIO::Private::ParseJsonBlob(JsonBlob);
					TestTrue(JsonTestName + " JSON should be successful.", Data.IsSet());
				}
			}
		});

		It("Fails with invalid JSON",[this]
		{
			FString InvalidJson = TEXT("{\"not opentrack\" : {}}");
			TOptional<FLiveLinkOpenTrackIOData> Data = UE::OpenTrackIO::Private::ParseJsonBlob(InvalidJson);
			
			TestTrue("Should have failed with bogus data", !Data.IsSet());
		});
		
		It("Parses CBOR", [this]
		{	
			for (const FString& TestName : Tests)
			{
				FString CborTestName = TestName + TEXT(".cbor");
				FString FullPath = GetSampleFile(TestName + TEXT(".cbor"));

				TArray<uint8> BinaryBlob;
				if (TestTrue("Parsed CBOR -> " + CborTestName, FFileHelper::LoadFileToArray(BinaryBlob, *FullPath)))
				{
					TOptional<FLiveLinkOpenTrackIOData> Data = UE::OpenTrackIO::Private::ParseCborBlob(BinaryBlob);
					TestTrue(CborTestName + " CBOR should be successful.", Data.IsSet());
				}
			}
		});
	});

	Describe("ReadPackets", [this]
	{
		It("Reads CBOR Packets", [this] {
			const FString CborPackets = "otio_cbor.packets";
			FString FullPath = GetSampleFile(CborPackets);

			TArray<uint8> PacketsBlob;
			TestTrue("Did load cbor packets blob.", FFileHelper::LoadFileToArray(PacketsBlob, *FullPath));

			TArrayView<uint8> AllPacketsView(PacketsBlob);
			uint64 Index = 0;
			for (const FOTIO_DataValidation& Item : CborValidationData)
			{
				TArrayView<uint8> PacketView = AllPacketsView.Slice(Index, AllPacketsView.Num()-Index);
				
				TOptional<FOpenTrackIOHeaderWithData> ParsedPayload = UE::OpenTrackIO::Private::ParseOpenTrackIOPacket(PacketView);
				FString ParsedPacket = TEXT("Cbor Parsed Packet No ") + FString::FromInt(Item.SequenceNumber); 
				TestTrue(ParsedPacket, ParsedPayload.IsSet());

				if (ParsedPayload)
				{
					const FLiveLinkOpenTrackIODatagramHeader& Header = ParsedPayload->Get<0>();
					const FLiveLinkOpenTrackIOData& Data = ParsedPayload->Get<1>();

					TestTrue(ParsedPacket + " Has Payload", Header.GetPayloadSize() > 0);
					TestTrue(ParsedPacket + " Matches Checksum", Item.Checksum == Header.Checksum);
					TestTrue(ParsedPacket + " Matches Sequence", Item.SequenceNumber == Header.SequenceNumber);
					Index += Header.GetPayloadSize() + sizeof(FLiveLinkOpenTrackIODatagramHeader); 
				}
				else
				{
					break;
				}
				
			}
		});
		It("Reads JSON Packets", [this] {
			const FString JsonPackets = "otio_json.packets";
			FString FullPath = GetSampleFile(JsonPackets);

			TArray<uint8> PacketsBlob;
			TestTrue("Did load packets blob.", FFileHelper::LoadFileToArray(PacketsBlob, *FullPath));

			TArrayView<uint8> AllPacketsView(PacketsBlob);
			uint64 Index = 0;
			for (const FOTIO_DataValidation& Item : JsonValidationData)
			{
				TArrayView<uint8> PacketView = AllPacketsView.Slice(Index, AllPacketsView.Num()-Index);
				
				TOptional<FOpenTrackIOHeaderWithData> ParsedPayload = UE::OpenTrackIO::Private::ParseOpenTrackIOPacket(PacketView);
				FString ParsedPacket = TEXT("JSON Parsed Packet No ") + FString::FromInt(Item.SequenceNumber); 
				TestTrue(ParsedPacket, ParsedPayload.IsSet());

				if (ParsedPayload)
				{
					const FLiveLinkOpenTrackIODatagramHeader& Header = ParsedPayload->Get<0>();
					const FLiveLinkOpenTrackIOData& Data = ParsedPayload->Get<1>();

					TestTrue(ParsedPacket + " Has Payload", Header.GetPayloadSize() > 0);
					TestTrue(ParsedPacket + " Matches Checksum", Item.Checksum == Header.Checksum);
					TestTrue(ParsedPacket + " Matches Sequence", Item.SequenceNumber == Header.SequenceNumber);
					Index += Header.GetPayloadSize() + sizeof(FLiveLinkOpenTrackIODatagramHeader); 
				}
				else
				{
					break;
				}
				
			}
		});
	});
}
	
}

#endif // WITH_DEV_AUTOMATION_TESTS

#endif // WITH_EDITOR
