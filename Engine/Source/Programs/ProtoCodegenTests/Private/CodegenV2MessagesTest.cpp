// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epicgames/codegentest/v2/catalog_service.grpc.pb.h"
#include "epicgames/codegentest/v2/return_service.grpc.pb.h"
#include "epicgames/codegentest/v2/shipment_service.grpc.pb.h"
#include "epicgames/codegentest/v2/shipment_types.pb.h"

#include <catch2/catch_test_macros.hpp>
#include <type_traits>

using namespace epicgames::codegentest::v2;
using namespace UE::Grpc;

TEST_CASE("ProtoCodegen::V2ShipmentMessagesRoundTrip", "[ProtoCodegen][MustPass]")
{
	FCreateShipmentRequest Request;
	Request.CarrierId.Emplace().Id = TEXT("carrier");
	Request.PackingConfig.Emplace().LabelSchema.Emplace().Text = TEXT("{\"type\":\"object\"}");
	Request.Manifest.Emplace().Parcels.Emplace_GetRef().Emplace().ParcelId.Emplace().Id = TEXT("parcel");
	FItem& Item = Request.Manifest.GetValue().Parcels[0].GetValue().Items.Emplace_GetRef().Emplace();
	Item.Blocks.Emplace_GetRef().Emplace().Block.Emplace<FString>(TEXT("literal"));
	FItemBlock& Ref = Item.Blocks.Emplace_GetRef().Emplace();
	Ref.Block.Emplace<FItemRef>();
	Ref.Block.Get<FItemRef>().Id = TEXT("ref-id");
	TArray<uint8> Bytes;
	REQUIRE(Request.SerializeToArray(Bytes));
	FCreateShipmentRequest Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	REQUIRE(Decoded.CarrierId.IsSet());
	CHECK(Decoded.CarrierId.GetValue().Id == TEXT("carrier"));
	REQUIRE(Decoded.PackingConfig.IsSet());
	REQUIRE(Decoded.PackingConfig.GetValue().LabelSchema.IsSet());
	CHECK(Decoded.PackingConfig.GetValue().LabelSchema.GetValue().Text == TEXT("{\"type\":\"object\"}"));
	REQUIRE(Decoded.Manifest.IsSet());
	REQUIRE(Decoded.Manifest.GetValue().Parcels.Num() == 1);
	REQUIRE(Decoded.Manifest.GetValue().Parcels[0].IsSet());
	REQUIRE(Decoded.Manifest.GetValue().Parcels[0].GetValue().Items.Num() == 1);
	REQUIRE(Decoded.Manifest.GetValue().Parcels[0].GetValue().Items[0].IsSet());
	const FItem& DecodedItem = Decoded.Manifest.GetValue().Parcels[0].GetValue().Items[0].GetValue();
	REQUIRE(DecodedItem.Blocks.Num() == 2);
	REQUIRE(DecodedItem.Blocks[0].IsSet());
	REQUIRE(DecodedItem.Blocks[1].IsSet());
	REQUIRE(DecodedItem.Blocks[0].GetValue().Block.IsType<FString>());
	REQUIRE(DecodedItem.Blocks[1].GetValue().Block.IsType<FItemRef>());
	CHECK(DecodedItem.Blocks[0].GetValue().Block.Get<FString>() == TEXT("literal"));
	CHECK(DecodedItem.Blocks[1].GetValue().Block.Get<FItemRef>().Id == TEXT("ref-id"));
}

TEST_CASE("ProtoCodegen::V2TrackShapesRoundTrip", "[ProtoCodegen][MustPass]")
{
	FTrackShipmentRequest Request;
	Request.ShipmentId.Emplace().Id = TEXT("shipment");
	Request.RouteInput.Emplace().RoutingKey.Emplace().Namespace = TEXT("input");
	Request.RouteInput.GetValue().RoutingKey.GetValue().Key = TEXT("no_label");
	TArray<uint8> Bytes;
	REQUIRE(Request.SerializeToArray(Bytes));
	FTrackShipmentRequest Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	REQUIRE(Decoded.RouteInput.IsSet());
	REQUIRE(Decoded.RouteInput.GetValue().RoutingKey.IsSet());
	CHECK(Decoded.RouteInput.GetValue().RoutingKey.GetValue().Key == TEXT("no_label"));
	CHECK_FALSE(Decoded.RouteInput.GetValue().LabelLayout.IsSet());

	FBatchTrackResponse Response;
	Response.IterationIndex = 7;
	Response.Status = ETrackStatus::TrackStatusInterrupt;
	FShipmentOutput& Output = Response.Outputs.Emplace_GetRef().Emplace();
	Output.Content.Emplace<FInlineText>();
	Output.Content.Get<FInlineText>().Text = TEXT("reply");
	Output.ItemRef.Emplace().Id = TEXT("output-id");
	Response.HoldReasons.Add(EHoldReason::HoldReasonReview);
	Response.Failure.Emplace().Reason = ETrackFailure_Reason::ReasonTimeout;
	Bytes.Reset();
	REQUIRE(Response.SerializeToArray(Bytes));
	FBatchTrackResponse DecodedResponse;
	REQUIRE(DecodedResponse.ParseFromArray(Bytes));
	CHECK(DecodedResponse.IterationIndex == 7);
	CHECK(DecodedResponse.Status == ETrackStatus::TrackStatusInterrupt);
	REQUIRE(DecodedResponse.Outputs.Num() == 1);
	REQUIRE(DecodedResponse.Outputs[0].IsSet());
	REQUIRE(DecodedResponse.Outputs[0].GetValue().GetContentCase() == FShipmentOutput::EContentCase::InlineText);
	CHECK(DecodedResponse.Outputs[0].GetValue().Content.Get<FInlineText>().Text == TEXT("reply"));
	REQUIRE(DecodedResponse.Outputs[0].GetValue().ItemRef.IsSet());
	CHECK(DecodedResponse.Outputs[0].GetValue().ItemRef.GetValue().Id == TEXT("output-id"));
	REQUIRE(DecodedResponse.HoldReasons.Num() == 1);
	CHECK(DecodedResponse.HoldReasons[0] == EHoldReason::HoldReasonReview);
	REQUIRE(DecodedResponse.Failure.IsSet());
	CHECK(DecodedResponse.Failure.GetValue().Reason == ETrackFailure_Reason::ReasonTimeout);
}

TEST_CASE("ProtoCodegen::V2CatalogMessagesRoundTrip", "[ProtoCodegen][MustPass]")
{
	FListCatalogsRequest Request;
	Request.Filter.Emplace<FString>(TEXT("vendor"));
	TArray<uint8> Bytes;
	REQUIRE(Request.SerializeToArray(Bytes));
	FListCatalogsRequest Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	REQUIRE(Decoded.GetFilterCase() == FListCatalogsRequest::EFilterCase::Vendor);
	CHECK(Decoded.Filter.Get<FString>() == TEXT("vendor"));

	FListCatalogsResponse Response;
	Response.Catalogs.Emplace_GetRef().Emplace().CatalogId.Emplace().Id = TEXT("catalog");
	Bytes.Reset();
	REQUIRE(Response.SerializeToArray(Bytes));
	FListCatalogsResponse DecodedResponse;
	REQUIRE(DecodedResponse.ParseFromArray(Bytes));
	REQUIRE(DecodedResponse.Catalogs.Num() == 1);
	REQUIRE(DecodedResponse.Catalogs[0].IsSet());
	REQUIRE(DecodedResponse.Catalogs[0].GetValue().CatalogId.IsSet());
	CHECK(DecodedResponse.Catalogs[0].GetValue().CatalogId.GetValue().Id == TEXT("catalog"));
}

TEST_CASE("ProtoCodegen::V2ShipmentServiceStubCompiles", "[ProtoCodegen][MustPass]")
{
	using FCatalogResult = decltype(DeclVal<FCatalogServiceStub&>().ListCatalogs(DeclVal<const FListCatalogsRequest&>()));
	static_assert(std::is_same_v<FCatalogResult, TFuture<FGrpcResult<FListCatalogsResponse>>>);
	using FCreateResult = decltype(DeclVal<FShipmentServiceStub&>().Create(DeclVal<const FCreateShipmentRequest&>()));
	using FTrackCall = decltype(DeclVal<FShipmentServiceStub&>().Track(DeclVal<const FTrackShipmentRequest&>()));
	using FBatchCall = decltype(DeclVal<FShipmentServiceStub&>().BatchTrack(DeclVal<const FBatchTrackRequest&>()));
	static_assert(std::is_same_v<FCreateResult, TFuture<FGrpcResult<FCreateShipmentResponse>>>);
	static_assert(std::is_same_v<FBatchCall, TSharedPtr<FGrpcServerStreamCall<FBatchTrackRequest, FBatchTrackResponse>>>);
	static_assert(std::is_same_v<FTrackCall, TSharedPtr<FGrpcServerStreamCall<FTrackShipmentRequest, FTrackShipmentResponse>>>);
	CHECK(true);
}

TEST_CASE("ProtoCodegen::V2ReservedFieldsAreSkipped", "[ProtoCodegen][MustPass]")
{
	FSubmitReturnRequest Request;
	Request.Description.Emplace(TEXT("damaged"));
	TArray<uint8> Bytes;
	REQUIRE(Request.SerializeToArray(Bytes));
	// A reserved field number (2) on the wire is skipped as an unknown field, not an error.
	Bytes.Append({ 0x12, 0x03, 0x61, 0x62, 0x63 });
	FSubmitReturnRequest Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	REQUIRE(Decoded.Description.IsSet());
	CHECK(Decoded.Description.GetValue() == TEXT("damaged"));
	CHECK(FReturnServiceStub::ServiceName == FString(TEXT("epicgames.codegentest.v2.ReturnService")));
}

namespace
{
	// Golden vector produced once with the workspace protoc (libprotoc 30.0,
	// Engine/Source/ThirdParty/Protobuf/30.0/bin/Win64/x64/Release/protoc.exe), run from
	// Engine/Source/Programs/ProtoCodegenTests/Proto:
	//
	//   protoc -I . --encode=epicgames.codegentest.v2.BatchTrackResponse \
	//       epicgames/codegentest/v2/shipment_service.proto < batch.txtpb > batch.bin
	//
	// batch.txtpb:
	//   iteration_index: 7
	//   outputs { mode: DELIVERY_MODE_COURIER mime_type: "text/plain" inline_text { text: "reply" } item_ref { id: "output-id" } }
	//   status: TRACK_STATUS_INTERRUPT
	//   hold_reasons: [HOLD_REASON_PAYMENT, HOLD_REASON_REVIEW]
	//   failure { reason: REASON_TIMEOUT }
	const uint8 GBatchTrackResponse[] = {
		0x08, 0x07, 0x12, 0x24, 0x08, 0x03, 0x12, 0x0a, 0x74, 0x65, 0x78, 0x74,
		0x2f, 0x70, 0x6c, 0x61, 0x69, 0x6e, 0x2a, 0x07, 0x0a, 0x05, 0x72, 0x65,
		0x70, 0x6c, 0x79, 0x32, 0x0b, 0x0a, 0x09, 0x6f, 0x75, 0x74, 0x70, 0x75,
		0x74, 0x2d, 0x69, 0x64, 0x18, 0x02, 0x22, 0x02, 0x01, 0x03, 0x2a, 0x02,
		0x08, 0x02,
	};
}

TEST_CASE("ProtoCodegen::V2BatchTrackResponseMatchesProtocGolden", "[ProtoCodegen][Golden][MustPass]")
{
	TArray<uint8> Golden;
	Golden.Append(GBatchTrackResponse, UE_ARRAY_COUNT(GBatchTrackResponse));

	FBatchTrackResponse Response;
	Response.IterationIndex = 7;
	{
		FShipmentOutput& Output = Response.Outputs.Emplace_GetRef().Emplace();
		Output.Mode = EDeliveryMode::DeliveryModeCourier;
		Output.MimeType = TEXT("text/plain");
		Output.Content.Emplace<FInlineText>();
		Output.Content.Get<FInlineText>().Text = TEXT("reply");
		Output.ItemRef.Emplace().Id = TEXT("output-id");
	}
	Response.Status = ETrackStatus::TrackStatusInterrupt;
	Response.HoldReasons = { EHoldReason::HoldReasonPayment, EHoldReason::HoldReasonReview };
	Response.Failure.Emplace().Reason = ETrackFailure_Reason::ReasonTimeout;

	// (a) byte-exact encode, and the size matches what was written.
	TArray<uint8> Bytes;
	REQUIRE(Response.SerializeToArray(Bytes));
	CHECK(Response.GetSerializedSize() == Bytes.Num());
	CHECK(Response.GetSerializedSize() == Golden.Num());
	CHECK(Bytes == Golden);

	// (b) decode the protoc bytes.
	FBatchTrackResponse Decoded;
	REQUIRE(Decoded.ParseFromArray(Golden));
	CHECK(Decoded.IterationIndex == 7);
	REQUIRE(Decoded.Outputs.Num() == 1);
	REQUIRE(Decoded.Outputs[0].IsSet());
	const FShipmentOutput& Out = Decoded.Outputs[0].GetValue();
	CHECK(Out.Mode == EDeliveryMode::DeliveryModeCourier);
	CHECK(Out.MimeType == TEXT("text/plain"));
	REQUIRE(Out.GetContentCase() == FShipmentOutput::EContentCase::InlineText);
	CHECK(Out.Content.Get<FInlineText>().Text == TEXT("reply"));
	REQUIRE(Out.ItemRef.IsSet());
	CHECK(Out.ItemRef.GetValue().Id == TEXT("output-id"));
	CHECK(Decoded.Status == ETrackStatus::TrackStatusInterrupt);
	REQUIRE(Decoded.HoldReasons.Num() == 2);
	CHECK(Decoded.HoldReasons[0] == EHoldReason::HoldReasonPayment);
	CHECK(Decoded.HoldReasons[1] == EHoldReason::HoldReasonReview);
	REQUIRE(Decoded.Failure.IsSet());
	CHECK(Decoded.Failure.GetValue().Reason == ETrackFailure_Reason::ReasonTimeout);

	TArray<uint8> Reencoded;
	REQUIRE(Decoded.SerializeToArray(Reencoded));
	CHECK(Reencoded == Golden);
}
