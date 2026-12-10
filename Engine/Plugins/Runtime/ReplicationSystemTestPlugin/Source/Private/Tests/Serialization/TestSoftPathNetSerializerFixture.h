// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/ReplicationSystemServerClientTestFixture.h"
#include "Iris/ReplicationSystem/NetExports.h"
#include "Iris/ReplicationSystem/NetTokenStore.h"
#include "Iris/ReplicationSystem/ObjectReferenceCache.h"
#include "Iris/Serialization/InternalNetSerializationContext.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetExportContext.h"
#include "Iris/Serialization/NetReferenceCollector.h"
#include "Iris/Serialization/NetSerializer.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/ScopeExit.h"

namespace UE::Net::Private
{

/**
 * Fixture shared by the FSoftObjectPath based serializers.
 *
 * Their asset paths are replicated as NetTokens, which needs a ReplicationSystem and an export scope that
 * TTestNetSerializerFixture does not set up. Server and client contexts are kept separate so a value can make the
 * full hop and be compared against tokens created locally.
 */
template<typename InSourceType>
class TTestSoftPathNetSerializerFixture : public FReplicationSystemServerClientTestFixture
{
public:
	typedef InSourceType SourceType;

	TTestSoftPathNetSerializerFixture(const FNetSerializer& InSerializer, const FNetSerializerConfig& InSerializerConfig)
	: Serializer(InSerializer)
	, SerializerConfig(InSerializerConfig)
	{
	}

protected:
	typedef FReplicationSystemServerClientTestFixture Super;

	virtual void SetUp() override;
	virtual void TearDown() override;

	/** Fills TestValues. Called once the ReplicationSystem is up so replicated objects can be created. */
	virtual void SetUpTestValues() = 0;

	/** The source types have no common constructor, so building a value from a path string is left to the derived fixture. */
	virtual SourceType MakeValue(const FString& PathString) const = 0;

	// Tests
	void TestQuantize();
	void TestCloneDynamicState();
	void TestFreeDynamicState();
	void TestSerialize();
	void TestRoundtripSerialize();
	void TestSerializeDelta();
	void TestIsEqual();
	void TestValidate();
	void TestAssetPathIsTokenized();
	void TestQuantizedEqualIgnoresTokenAuthority();

	// Helpers
	void Quantize(FNetSerializationContext& Context, const SourceType& Source, void* StateBuffer);
	void Dequantize(FNetSerializationContext& Context, const void* StateBuffer, SourceType& Target);
	bool IsEqual(FNetSerializationContext& Context, const SourceType& Value0, const SourceType& Value1);
	bool IsQuantizedEqual(FNetSerializationContext& Context, const void* QuantizedValue0, const void* QuantizedValue1);
	void FreeDynamicState(FNetSerializationContext& Context, void* StateBuffer);
	void CollectAndAppendExports(FNetSerializationContext& Context, void* StateBuffer);

	/** Serializes a quantized value into BitStreamBuffer0 and returns the number of bits written. */
	uint32 SerializeQuantized(FNetSerializationContext& Context, const void* StateBuffer);

	/** Quantizes and serializes a value on the server, exports included, and deserializes it on the client. */
	void SerializeToClient(const SourceType& Value, void* ServerStateBuffer, void* ClientStateBuffer);

	const FNetSerializer& Serializer;
	const FNetSerializerConfig& SerializerConfig;

	TArray<SourceType> TestValues;

	FNetSerializationContext ServerNetSerializationContext;
	FInternalNetSerializationContext ServerInternalContext;

	FNetSerializationContext ClientNetSerializationContext;
	FInternalNetSerializationContext ClientInternalContext;

	FNetBitStreamReader Reader;
	FNetBitStreamWriter Writer;

	// Export context
	FNetExports NetExports;

	enum : uint32
	{
		BufferSize = 1024,
	};

	alignas(16) uint8 StateBuffer0[BufferSize] = {};
	alignas(16) uint8 StateBuffer1[BufferSize] = {};
	alignas(16) uint8 StateBuffer2[BufferSize] = {};

	alignas(16) uint8 BitStreamBuffer0[BufferSize] = {};

	FReplicationSystemTestClient* Client = nullptr;
};

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::SetUp()
{
	Super::SetUp();

	Client = CreateClient();

	// Setup NetSerializationContexts that can serialize and allows memory allocations
	{
		ServerNetSerializationContext = FNetSerializationContext(&Reader, &Writer);
		ServerNetSerializationContext.SetInternalContext(&ServerInternalContext);
		ServerNetSerializationContext.SetLocalConnectionId(Client->ConnectionIdOnServer);

		{
			const FReplicationSystemTestNode::FConnectionInfo& ConnectionInfo = Server->GetConnectionInfo(Client->ConnectionIdOnServer);
			FNetTokenStore* ServerTokenStore = Server->GetReplicationSystem()->GetNetTokenStore();

			FInternalNetSerializationContext TempServerInternalContext;
			FInternalNetSerializationContext::FInitParameters TempServerInternalContextInitParams;
			TempServerInternalContextInitParams.ReplicationSystem = Server->GetReplicationSystem();
			TempServerInternalContextInitParams.ObjectResolveContext.RemoteNetTokenStoreState = ServerTokenStore->GetRemoteNetTokenStoreState(Client->ConnectionIdOnServer);
			TempServerInternalContextInitParams.ObjectResolveContext.ConnectionId = ConnectionInfo.ConnectionId;
			TempServerInternalContext.Init(TempServerInternalContextInitParams);

			ServerInternalContext = MoveTemp(TempServerInternalContext);
		}

		{
			const FReplicationSystemTestNode::FConnectionInfo& ConnectionInfo = Client->GetConnectionInfo(Client->LocalConnectionId);
			FNetTokenStore* ClientTokenStore = Client->GetReplicationSystem()->GetNetTokenStore();

			FInternalNetSerializationContext TempClientInternalContext;
			FInternalNetSerializationContext::FInitParameters TempClientInternalContextInitParams;
			TempClientInternalContextInitParams.ReplicationSystem = Client->GetReplicationSystem();
			TempClientInternalContextInitParams.ObjectResolveContext.RemoteNetTokenStoreState = ClientTokenStore->GetRemoteNetTokenStoreState(Client->LocalConnectionId);
			TempClientInternalContextInitParams.ObjectResolveContext.ConnectionId = ConnectionInfo.ConnectionId;
			TempClientInternalContext.Init(TempClientInternalContextInitParams);

			ClientInternalContext = MoveTemp(TempClientInternalContext);
		}

		ClientNetSerializationContext = FNetSerializationContext(&Reader, &Writer);
		ClientNetSerializationContext.SetInternalContext(&ClientInternalContext);
		ClientNetSerializationContext.SetLocalConnectionId(Client->LocalConnectionId);
	}

	SetUpTestValues();
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TearDown()
{
	TestValues.Reset();

	Super::TearDown();
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::Quantize(FNetSerializationContext& Context, const SourceType& Source, void* StateBuffer)
{
	FNetQuantizeArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source = NetSerializerValuePointer(&Source);
	Args.Target = NetSerializerValuePointer(StateBuffer);
	Serializer.Quantize(Context, Args);
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::Dequantize(FNetSerializationContext& Context, const void* StateBuffer, SourceType& Target)
{
	FNetDequantizeArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source = NetSerializerValuePointer(StateBuffer);
	Args.Target = NetSerializerValuePointer(&Target);
	Serializer.Dequantize(Context, Args);
}

template<typename SourceType>
bool TTestSoftPathNetSerializerFixture<SourceType>::IsEqual(FNetSerializationContext& Context, const SourceType& Value0, const SourceType& Value1)
{
	FNetIsEqualArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source0 = NetSerializerValuePointer(&Value0);
	Args.Source1 = NetSerializerValuePointer(&Value1);
	Args.bStateIsQuantized = false;
	return Serializer.IsEqual(Context, Args);
}

template<typename SourceType>
bool TTestSoftPathNetSerializerFixture<SourceType>::IsQuantizedEqual(FNetSerializationContext& Context, const void* QuantizedValue0, const void* QuantizedValue1)
{
	FNetIsEqualArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source0 = NetSerializerValuePointer(QuantizedValue0);
	Args.Source1 = NetSerializerValuePointer(QuantizedValue1);
	Args.bStateIsQuantized = true;
	return Serializer.IsEqual(Context, Args);
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::FreeDynamicState(FNetSerializationContext& Context, void* StateBuffer)
{
	FNetFreeDynamicStateArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source = NetSerializerValuePointer(StateBuffer);
	Serializer.FreeDynamicState(Context, Args);
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::CollectAndAppendExports(FNetSerializationContext& Context, void* StateBuffer)
{
	FNetExportContext* ExportContext = Context.GetExportContext();
	if (!ExportContext || !EnumHasAnyFlags(Serializer.Traits, ENetSerializerTraits::HasCustomNetReference))
	{
		return;
	}

	FNetReferenceCollector Collector(ENetReferenceCollectorTraits::OnlyCollectReferencesThatCanBeExported);

	FNetCollectReferencesArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source = NetSerializerValuePointer(StateBuffer);
	Args.Collector = NetSerializerValuePointer(&Collector);

	Serializer.CollectNetReferences(Context, Args);

	for (const FNetReferenceCollector::FReferenceInfo& Info : MakeArrayView(Collector.GetCollectedReferences()))
	{
		Context.GetInternalContext()->ObjectReferenceCache->AddPendingExport(*ExportContext, Info.Reference);
	}
}

template<typename SourceType>
uint32 TTestSoftPathNetSerializerFixture<SourceType>::SerializeQuantized(FNetSerializationContext& Context, const void* StateBuffer)
{
	FNetSerializeArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	Args.Source = NetSerializerValuePointer(StateBuffer);

	FNetBitStreamWriter* BitStreamWriter = Context.GetBitStreamWriter();
	BitStreamWriter->InitBytes(BitStreamBuffer0, sizeof(BitStreamBuffer0));
	Serializer.Serialize(Context, Args);
	BitStreamWriter->CommitWrites();

	return BitStreamWriter->GetPosBits();
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestQuantize()
{
	// Quantization creates NetTokens, which requires an export scope.
	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	for (const SourceType& Value : TestValues)
	{
		Quantize(ServerNetSerializationContext, Value, StateBuffer0);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
		UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

		SourceType DequantizedValue;
		Dequantize(ServerNetSerializationContext, StateBuffer0, DequantizedValue);
		UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, Value, DequantizedValue));
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestCloneDynamicState()
{
	FNetCloneDynamicStateArgs CloneArgs = {};
	CloneArgs.Version = Serializer.Version;
	CloneArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	CloneArgs.Source = NetSerializerValuePointer(StateBuffer0);
	CloneArgs.Target = NetSerializerValuePointer(StateBuffer1);

	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	for (const SourceType& Value : TestValues)
	{
		Quantize(ServerNetSerializationContext, Value, StateBuffer0);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };

		// The serializer expects a clone of the entire state as described by a ReplicationStateDescriptor to have happened first.
		FMemory::Memcpy(StateBuffer1, StateBuffer0, sizeof(StateBuffer0));
		Serializer.CloneDynamicState(ServerNetSerializationContext, CloneArgs);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };

		// Free the original so the clone cannot be sharing its allocation.
		FreeDynamicState(ServerNetSerializationContext, StateBuffer0);

		SourceType DequantizedValue;
		Dequantize(ServerNetSerializationContext, StateBuffer1, DequantizedValue);
		UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, Value, DequantizedValue));
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestFreeDynamicState()
{
	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	for (const SourceType& Value : TestValues)
	{
		Quantize(ServerNetSerializationContext, Value, StateBuffer0);

		FreeDynamicState(ServerNetSerializationContext, StateBuffer0);

		// Make sure FreeDynamicState is idempotent.
		FreeDynamicState(ServerNetSerializationContext, StateBuffer0);
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestSerialize()
{
	FNetDeserializeArgs DeserializeArgs = {};
	DeserializeArgs.Version = Serializer.Version;
	DeserializeArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	DeserializeArgs.Target = NetSerializerValuePointer(StateBuffer1);

	// Nothing needs to be exported as we are writing and reading serverside, but an export scope must still be open.
	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	for (const SourceType& Value : TestValues)
	{
		Quantize(ServerNetSerializationContext, Value, StateBuffer0);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };

		const uint32 BitsWritten = SerializeQuantized(ServerNetSerializationContext, StateBuffer0);
		UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

		ServerNetSerializationContext.GetBitStreamReader()->InitBits(BitStreamBuffer0, BitsWritten);
		Serializer.Deserialize(ServerNetSerializationContext, DeserializeArgs);
		UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

		UE_NET_ASSERT_TRUE(IsQuantizedEqual(ServerNetSerializationContext, StateBuffer0, StateBuffer1));

		SourceType DequantizedValue;
		Dequantize(ServerNetSerializationContext, StateBuffer1, DequantizedValue);
		UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, Value, DequantizedValue));
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::SerializeToClient(const SourceType& Value, void* ServerStateBuffer, void* ClientStateBuffer)
{
	// A fresh scope per value so the tokens are exported rather than assumed already known.
	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	Quantize(ServerNetSerializationContext, Value, ServerStateBuffer);

	FNetSerializeArgs SerializeArgs = {};
	SerializeArgs.Version = Serializer.Version;
	SerializeArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	SerializeArgs.Source = NetSerializerValuePointer(ServerStateBuffer);

	ServerNetSerializationContext.GetBitStreamWriter()->InitBytes(BitStreamBuffer0, sizeof(BitStreamBuffer0));
	Serializer.Serialize(ServerNetSerializationContext, SerializeArgs);

	CollectAndAppendExports(ServerNetSerializationContext, ServerStateBuffer);

	// Write exports, including the name tokens appended during Serialize.
	const uint32 ExportsPos = ServerNetSerializationContext.GetBitStreamWriter()->GetPosBits();
	ServerNetSerializationContext.GetInternalContext()->ObjectReferenceCache->WritePendingExports(ServerNetSerializationContext, 0);

	ServerNetSerializationContext.GetBitStreamWriter()->CommitWrites();
	UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

	FNetDeserializeArgs DeserializeArgs = {};
	DeserializeArgs.Version = Serializer.Version;
	DeserializeArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	DeserializeArgs.Target = NetSerializerValuePointer(ClientStateBuffer);

	TArray<FNetRefHandle> MustBeMappedReferences;
	EIrisAsyncLoadingPriority IrisAsyncLoadingPriority = EIrisAsyncLoadingPriority::Default;

	ClientNetSerializationContext.GetBitStreamReader()->InitBits(BitStreamBuffer0, ServerNetSerializationContext.GetBitStreamWriter()->GetPosBits());

	ClientNetSerializationContext.GetBitStreamReader()->Seek(ExportsPos);
	ClientNetSerializationContext.GetInternalContext()->ObjectReferenceCache->ReadExports(FNetRefHandle(), ClientNetSerializationContext, &MustBeMappedReferences, IrisAsyncLoadingPriority);
	ClientNetSerializationContext.GetBitStreamReader()->Seek(0U);

	Serializer.Deserialize(ClientNetSerializationContext, DeserializeArgs);
	UE_NET_ASSERT_FALSE(ClientNetSerializationContext.HasErrorOrOverflow());
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestRoundtripSerialize()
{
	for (const SourceType& Value : TestValues)
	{
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
		ON_SCOPE_EXIT { FreeDynamicState(ClientNetSerializationContext, StateBuffer1); };

		SerializeToClient(Value, StateBuffer0, StateBuffer1);

		SourceType DequantizedValue;
		Dequantize(ClientNetSerializationContext, StateBuffer1, DequantizedValue);
		UE_NET_ASSERT_TRUE(IsEqual(ClientNetSerializationContext, Value, DequantizedValue));
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestSerializeDelta()
{
	FNetSerializeDeltaArgs SerializeDeltaArgs = {};
	SerializeDeltaArgs.Version = Serializer.Version;
	SerializeDeltaArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	SerializeDeltaArgs.Source = NetSerializerValuePointer(StateBuffer1);
	SerializeDeltaArgs.Prev = NetSerializerValuePointer(StateBuffer0);

	FNetDeserializeDeltaArgs DeserializeDeltaArgs = {};
	DeserializeDeltaArgs.Version = Serializer.Version;
	DeserializeDeltaArgs.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);
	DeserializeDeltaArgs.Target = NetSerializerValuePointer(StateBuffer2);
	DeserializeDeltaArgs.Prev = NetSerializerValuePointer(StateBuffer0);

	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	// Test each value delta compressed against all other values.
	for (const SourceType& PrevValue : TestValues)
	{
		Quantize(ServerNetSerializationContext, PrevValue, StateBuffer0);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };

		for (const SourceType& Value : TestValues)
		{
			Quantize(ServerNetSerializationContext, Value, StateBuffer1);
			ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };
			ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer2); };

			ServerNetSerializationContext.GetBitStreamWriter()->InitBytes(BitStreamBuffer0, sizeof(BitStreamBuffer0));
			Serializer.SerializeDelta(ServerNetSerializationContext, SerializeDeltaArgs);
			ServerNetSerializationContext.GetBitStreamWriter()->CommitWrites();
			UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

			ServerNetSerializationContext.GetBitStreamReader()->InitBits(BitStreamBuffer0, ServerNetSerializationContext.GetBitStreamWriter()->GetPosBits());
			Serializer.DeserializeDelta(ServerNetSerializationContext, DeserializeDeltaArgs);
			UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

			UE_NET_ASSERT_TRUE(IsQuantizedEqual(ServerNetSerializationContext, StateBuffer1, StateBuffer2));
		}
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestIsEqual()
{
	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	const int32 TestValueCount = TestValues.Num();
	for (int32 ValueIndex = 0; ValueIndex < TestValueCount; ++ValueIndex)
	{
		const SourceType& Value = TestValues[ValueIndex];

		UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, Value, Value));

		Quantize(ServerNetSerializationContext, Value, StateBuffer0);
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
		ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };

		// Each value is also compared against the next.
		const SourceType& OtherValue = TestValues[(ValueIndex + 1) % TestValueCount];
		const bool bValuesAreEqual = Value == OtherValue;

		UE_NET_ASSERT_EQ(IsEqual(ServerNetSerializationContext, Value, OtherValue), bValuesAreEqual);

		Quantize(ServerNetSerializationContext, OtherValue, StateBuffer1);
		UE_NET_ASSERT_EQ(IsQuantizedEqual(ServerNetSerializationContext, StateBuffer0, StateBuffer1), bValuesAreEqual);
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestValidate()
{
	FNetValidateArgs Args = {};
	Args.Version = Serializer.Version;
	Args.NetSerializerConfig = NetSerializerConfigParam(&SerializerConfig);

	for (const SourceType& Value : TestValues)
	{
		Args.Source = NetSerializerValuePointer(&Value);
		UE_NET_ASSERT_TRUE(Serializer.Validate(ServerNetSerializationContext, Args));
	}
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestAssetPathIsTokenized()
{
	const FString LongName = FString::ChrN(200, TCHAR('A'));
	const SourceType ShortPathValue = MakeValue(TEXT("/Game/S.S"));
	const SourceType LongPathValue = MakeValue(FString::Printf(TEXT("/Game/%s.%s"), *LongName, *LongName));

	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	Quantize(ServerNetSerializationContext, ShortPathValue, StateBuffer0);
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
	const uint32 ShortPathBits = SerializeQuantized(ServerNetSerializationContext, StateBuffer0);
	UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

	Quantize(ServerNetSerializationContext, LongPathValue, StateBuffer1);
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };
	const uint32 LongPathBits = SerializeQuantized(ServerNetSerializationContext, StateBuffer1);
	UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

	// The asset path is sent as two tokens, so its length must not show up on the wire.
	UE_NET_ASSERT_LT(LongPathBits, ShortPathBits + 64U);

	// A path that failed to tokenize would be just as small, so make sure it survived quantization.
	SourceType DequantizedValue;
	Dequantize(ServerNetSerializationContext, StateBuffer1, DequantizedValue);
	UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, LongPathValue, DequantizedValue));
}

template<typename SourceType>
void TTestSoftPathNetSerializerFixture<SourceType>::TestQuantizedEqualIgnoresTokenAuthority()
{
	// A single named value rather than TestValues, as a null path has no tokens to disagree about.
	const SourceType Value = MakeValue(TEXT("/Game/TokenAuthority.TokenAuthority"));

	// The client has to assign its own tokens before it learns the authority ones.
	{
		FNetExportContext::FBatchExports CurrentPacketBatchExports;
		FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ClientNetSerializationContext, CurrentPacketBatchExports);

		Quantize(ClientNetSerializationContext, Value, StateBuffer2);
	}
	ON_SCOPE_EXIT { FreeDynamicState(ClientNetSerializationContext, StateBuffer2); };
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
	ON_SCOPE_EXIT { FreeDynamicState(ClientNetSerializationContext, StateBuffer1); };

	// StateBuffer1 ends up holding authority assigned tokens, StateBuffer2 client assigned ones for the same names.
	SerializeToClient(Value, StateBuffer0, StateBuffer1);

	// The tokens have to differ, or the comparison below would pass without the authority handling ever being reached.
	UE_NET_ASSERT_NE(FMemory::Memcmp(StateBuffer1, StateBuffer2, 2*sizeof(FNetToken)), 0);

	UE_NET_ASSERT_TRUE(IsQuantizedEqual(ClientNetSerializationContext, StateBuffer1, StateBuffer2));
}

}
