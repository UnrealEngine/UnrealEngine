// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epicgames/codegentest/v1/common.pb.h"
#include "epicgames/codegentest/v1/node.pb.h"
#include "epicgames/codegentest/v1/order_service.grpc.pb.h"
#include "epicgames/codegentest/v2/shipment_types.pb.h"

#include <catch2/catch_test_macros.hpp>
#include <type_traits>

using namespace epicgames::codegentest::v1;
using namespace UE::Grpc;

TEST_CASE("ProtoCodegen::V1NodeTreeRoundTrip", "[ProtoCodegen][MustPass]")
{
	// Recursive message, map with a self-typed value, optional scalars and fields named like keywords.
	FNode Root;
	Root.Type = EType::Object;
	Root.Format.Emplace(TEXT("fmt"));
	Root.Nullable.Emplace(false);
	Root.MinItems.Emplace(-5);
	Root.MaxItems.Emplace(int64(1) << 40);
	Root.Minimum.Emplace(-1.5);
	Root.Maximum.Emplace(2.5);
	Root.Enum.Add(TEXT("a"));
	Root.Enum.Add(TEXT("b"));
	Root.PropertyOrderings.Add(TEXT("child"));
	Root.Required.Add(TEXT("child"));
	Root.Items.Emplace().Type = EType::Array;
	FNode& Child = Root.Properties.Add(TEXT("child")).Emplace();
	Child.Type = EType::Integer;
	Child.Description.Emplace(TEXT("leaf"));
	Root.AnyOf.Emplace_GetRef().Emplace().Type = EType::Boolean;

	TArray<uint8> Bytes;
	REQUIRE(Root.SerializeToArray(Bytes));
	FNode Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	CHECK(Decoded.Type == EType::Object);
	REQUIRE(Decoded.Format.IsSet());
	CHECK(Decoded.Format.GetValue() == TEXT("fmt"));
	REQUIRE(Decoded.Nullable.IsSet());
	CHECK_FALSE(Decoded.Nullable.GetValue());
	REQUIRE(Decoded.MinItems.IsSet());
	CHECK(Decoded.MinItems.GetValue() == -5);
	REQUIRE(Decoded.MaxItems.IsSet());
	CHECK(Decoded.MaxItems.GetValue() == (int64(1) << 40));
	REQUIRE(Decoded.Minimum.IsSet());
	CHECK(Decoded.Minimum.GetValue() == -1.5);
	REQUIRE(Decoded.Maximum.IsSet());
	CHECK(Decoded.Maximum.GetValue() == 2.5);
	REQUIRE(Decoded.Enum.Num() == 2);
	CHECK(Decoded.Enum[1] == TEXT("b"));
	REQUIRE(Decoded.Required.Num() == 1);
	REQUIRE(Decoded.PropertyOrderings.Num() == 1);
	CHECK(Decoded.PropertyOrderings[0] == TEXT("child"));
	REQUIRE(Decoded.Items.IsSet());
	CHECK(Decoded.Items.GetValue().Type == EType::Array);
	REQUIRE(Decoded.Properties.Contains(TEXT("child")));
	REQUIRE(Decoded.Properties[TEXT("child")].IsSet());
	CHECK(Decoded.Properties[TEXT("child")].GetValue().Type == EType::Integer);
	REQUIRE(Decoded.Properties[TEXT("child")].GetValue().Description.IsSet());
	CHECK(Decoded.Properties[TEXT("child")].GetValue().Description.GetValue() == TEXT("leaf"));
	REQUIRE(Decoded.AnyOf.Num() == 1);
	REQUIRE(Decoded.AnyOf[0].IsSet());
	CHECK(Decoded.AnyOf[0].GetValue().Type == EType::Boolean);

	// Unset optionals stay unset after a round trip.
	FNode Empty;
	Bytes.Reset();
	REQUIRE(Empty.SerializeToArray(Bytes));
	FNode DecodedEmpty;
	REQUIRE(DecodedEmpty.ParseFromArray(Bytes));
	CHECK_FALSE(DecodedEmpty.Format.IsSet());
	CHECK_FALSE(DecodedEmpty.Nullable.IsSet());
	CHECK_FALSE(DecodedEmpty.Items.IsSet());
}

TEST_CASE("ProtoCodegen::V1BodyOneofAndBytesRoundTrip", "[ProtoCodegen][MustPass]")
{
	FEnvelope Envelope;
	Envelope.Role = ERole::RoleGuest;
	Envelope.OwnerId.Emplace().Id = TEXT("owner");
	FBody& Raw = Envelope.Bodies.Emplace_GetRef().Emplace();
	Raw.Kind = EBodyKind::BodyKindDetail;
	Raw.Content.Emplace<FRawData>();
	Raw.Content.Get<FRawData>().MimeType = TEXT("application/octet-stream");
	Raw.Content.Get<FRawData>().Data = { 0x00, 0x01, 0xfe, 0xff };
	Raw.Content.Get<FRawData>().Timing.Emplace().Ratio.Emplace().Num = 30;
	Raw.Content.Get<FRawData>().Timing.GetValue().Duration = 1234;
	Raw.Content.Get<FRawData>().Timing.GetValue().Last = true;
	FBody& Blocks = Envelope.Bodies.Emplace_GetRef().Emplace();
	Blocks.Content.Emplace<FBlockList>();
	Blocks.Content.Get<FBlockList>().Blocks.Emplace_GetRef().Emplace().Block.Emplace<FString>(TEXT("text"));
	{
		FBlockItem& RefItem = Blocks.Content.Get<FBlockList>().Blocks.Emplace_GetRef().Emplace();
		RefItem.Block.Emplace<FBodyId>();
		RefItem.Block.Get<FBodyId>().Id = TEXT("ref");
	}

	TArray<uint8> Bytes;
	REQUIRE(Envelope.SerializeToArray(Bytes));
	FEnvelope Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	CHECK(Decoded.Role == ERole::RoleGuest);
	REQUIRE(Decoded.OwnerId.IsSet());
	CHECK(Decoded.OwnerId.GetValue().Id == TEXT("owner"));
	REQUIRE(Decoded.Bodies.Num() == 2);
	REQUIRE(Decoded.Bodies[0].IsSet());
	REQUIRE(Decoded.Bodies[1].IsSet());
	const FBody& DecodedRaw = Decoded.Bodies[0].GetValue();
	CHECK(DecodedRaw.Kind == EBodyKind::BodyKindDetail);
	REQUIRE(DecodedRaw.GetContentCase() == FBody::EContentCase::RawData);
	CHECK(DecodedRaw.Content.Get<FRawData>().MimeType == TEXT("application/octet-stream"));
	REQUIRE(DecodedRaw.Content.Get<FRawData>().Data.Num() == 4);
	CHECK(DecodedRaw.Content.Get<FRawData>().Data[2] == 0xfe);
	REQUIRE(DecodedRaw.Content.Get<FRawData>().Timing.IsSet());
	REQUIRE(DecodedRaw.Content.Get<FRawData>().Timing.GetValue().Ratio.IsSet());
	CHECK(DecodedRaw.Content.Get<FRawData>().Timing.GetValue().Ratio.GetValue().Num == 30);
	CHECK(DecodedRaw.Content.Get<FRawData>().Timing.GetValue().Duration == 1234);
	CHECK(DecodedRaw.Content.Get<FRawData>().Timing.GetValue().Last);
	const FBody& DecodedBlocks = Decoded.Bodies[1].GetValue();
	REQUIRE(DecodedBlocks.GetContentCase() == FBody::EContentCase::Blocks);
	REQUIRE(DecodedBlocks.Content.Get<FBlockList>().Blocks.Num() == 2);
	REQUIRE(DecodedBlocks.Content.Get<FBlockList>().Blocks[0].IsSet());
	REQUIRE(DecodedBlocks.Content.Get<FBlockList>().Blocks[1].IsSet());
	REQUIRE(DecodedBlocks.Content.Get<FBlockList>().Blocks[0].GetValue().Block.IsType<FString>());
	REQUIRE(DecodedBlocks.Content.Get<FBlockList>().Blocks[1].GetValue().Block.IsType<FBodyId>());
	CHECK(DecodedBlocks.Content.Get<FBlockList>().Blocks[0].GetValue().Block.Get<FString>() == TEXT("text"));
	CHECK(DecodedBlocks.Content.Get<FBlockList>().Blocks[1].GetValue().Block.Get<FBodyId>().Id == TEXT("ref"));
}

TEST_CASE("ProtoCodegen::V1OrderRequestsRoundTrip", "[ProtoCodegen][MustPass]")
{
	FPlaceOrderRequest Request;
	Request.CustomerId.Emplace().Id = TEXT("customer");
	Request.Shipping.Emplace().Carrier = TEXT("ground");
	Request.Shipping.GetValue().Note.Emplace(TEXT("leave at door"));
	Request.Lines.Emplace_GetRef().Emplace().Sku = TEXT("sku-1");
	Request.Lines[0].GetValue().Quantity = 3;
	Request.Lines[0].GetValue().Category = EItemCategory::ItemCategoryPerishable;
	Request.RequesterRole = ERole::RoleAdmin;
	Request.LineFormat.Emplace().Type = EType::String;
	TArray<uint8> Bytes;
	REQUIRE(Request.SerializeToArray(Bytes));
	FPlaceOrderRequest Decoded;
	REQUIRE(Decoded.ParseFromArray(Bytes));
	REQUIRE(Decoded.CustomerId.IsSet());
	CHECK(Decoded.CustomerId.GetValue().Id == TEXT("customer"));
	REQUIRE(Decoded.Shipping.IsSet());
	CHECK(Decoded.Shipping.GetValue().Carrier == TEXT("ground"));
	REQUIRE(Decoded.Shipping.GetValue().Note.IsSet());
	CHECK(Decoded.Shipping.GetValue().Note.GetValue() == TEXT("leave at door"));
	REQUIRE(Decoded.Lines.Num() == 1);
	REQUIRE(Decoded.Lines[0].IsSet());
	CHECK(Decoded.Lines[0].GetValue().Quantity == 3);
	CHECK(Decoded.Lines[0].GetValue().Category == EItemCategory::ItemCategoryPerishable);
	CHECK(Decoded.RequesterRole == ERole::RoleAdmin);
	CHECK_FALSE(Decoded.OwnerId.IsSet());
	REQUIRE(Decoded.LineFormat.IsSet());
	CHECK(Decoded.LineFormat.GetValue().Type == EType::String);

	FCancelOrderRequest Cancel;
	Cancel.OrderId.Emplace().Id = TEXT("order");
	Cancel.Target.Emplace<FEnvelope>();
	Cancel.Target.Get<FEnvelope>().Role = ERole::RoleAdmin;
	Bytes.Reset();
	REQUIRE(Cancel.SerializeToArray(Bytes));
	FCancelOrderRequest DecodedCancel;
	REQUIRE(DecodedCancel.ParseFromArray(Bytes));
	REQUIRE(DecodedCancel.GetTargetCase() == FCancelOrderRequest::ETargetCase::Notice);
	CHECK(DecodedCancel.Target.Get<FEnvelope>().Role == ERole::RoleAdmin);

	FCancelOrderRequest TextCancel;
	TextCancel.Target.Emplace<FString>(TEXT("changed my mind"));
	Bytes.Reset();
	REQUIRE(TextCancel.SerializeToArray(Bytes));
	FCancelOrderRequest DecodedText;
	REQUIRE(DecodedText.ParseFromArray(Bytes));
	REQUIRE(DecodedText.GetTargetCase() == FCancelOrderRequest::ETargetCase::ReasonText);
	CHECK(DecodedText.Target.Get<FString>() == TEXT("changed my mind"));
}

TEST_CASE("ProtoCodegen::V1OrderServiceStubCompiles", "[ProtoCodegen][MustPass]")
{
	using FPlaceResult = decltype(DeclVal<FOrderServiceStub&>().PlaceOrder(DeclVal<const FPlaceOrderRequest&>()));
	using FWatchCall = decltype(DeclVal<FOrderServiceStub&>().WatchOrder(DeclVal<const FWatchOrderRequest&>()));
	using FBatchCall = decltype(DeclVal<FOrderServiceStub&>().BatchWatchOrders(DeclVal<const FBatchWatchOrdersRequest&>()));
	static_assert(std::is_same_v<FPlaceResult, TFuture<FGrpcResult<FPlaceOrderResponse>>>);
	static_assert(std::is_same_v<FWatchCall, TSharedPtr<FGrpcServerStreamCall<FWatchOrderRequest, FWatchOrderResponse>>>);
	static_assert(std::is_same_v<FBatchCall, TSharedPtr<FGrpcServerStreamCall<FBatchWatchOrdersRequest, FBatchWatchOrdersResponse>>>);
	CHECK(FOrderServiceStub::ServiceName == FString(TEXT("epicgames.codegentest.v1.OrderService")));
}

TEST_CASE("ProtoCodegen::VersionedPackagesStayDistinct", "[ProtoCodegen][MustPass]")
{
	// v1 and v2 declare same-named types; each lives in its own versioned namespace.
	static_assert(!std::is_same_v<epicgames::codegentest::v1::ERole, epicgames::codegentest::v2::ERole>);
	static_assert(!std::is_same_v<epicgames::codegentest::v1::EItemCategory, epicgames::codegentest::v2::EItemCategory>);
	static_assert(!std::is_same_v<epicgames::codegentest::v1::FRatio, epicgames::codegentest::v2::FRatio>);
	CHECK(static_cast<int32>(epicgames::codegentest::v1::ERole::RoleGuest) == static_cast<int32>(epicgames::codegentest::v2::ERole::RoleGuest));
}
