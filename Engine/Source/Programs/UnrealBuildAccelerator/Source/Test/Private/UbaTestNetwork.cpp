// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaBinaryReaderWriter.h"
#include "UbaCrypto.h"
#include "UbaPlatform.h"
#include "UbaNetworkClient.h"
#include "UbaNetworkServer.h"
#include "UbaNetworkMessage.h"
#include "UbaNetworkBackendTcp.h"
#include "UbaNetworkBackendMemory.h"
#include "UbaTest.h"

UBA_DEFINE_TEST_GROUP(Network, 60)

namespace uba
{
	UBA_TEST(Network, ListenStatus)
	{
		NetworkBackendTcp listener(logger.m_writer);
		NetworkBackendTcp peer(logger.m_writer);
		ManualResetEvent entered(EventCreate);
		ManualResetEvent release(EventCreate);
		constexpr u16 port = 1243;
		auto cleanup = MakeGuard([&]() { release.Set(); listener.StopListen(); });
		CHECK_TRUE(listener.StartListen(logger, port, TC("127.0.0.1"), [&](void*, const sockaddr&)
			{
				entered.Set();
				release.IsSet(); // Hold setup while another thread takes the diagnostic snapshot.
				return false;
			}));
		StringBuffer<2048> status;
		listener.AppendListenStatus(status, port);
		CHECK_TRUE(status.Contains(TC("accepted=0 callbacks=0")));
		CHECK_TRUE(peer.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr&, bool*)
			{
				peer.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
				peer.SetRecvCallbacks(connection, nullptr, 1, [](void*, const Guid&, u8*, void*&, u8*&, u32&) { return false; }, nullptr, TC("ListenStatus"));
				peer.SetAutoDelete(connection);
				return true;
			}, port));
		CHECK_TRUE(entered.IsSet(3000));
		status.Clear();
		listener.AppendListenStatus(status, port);
		CHECK_TRUE(status.Contains(TC("stage=Callback")));
		CHECK_TRUE(status.Contains(TC("accepted=1 callbacks=1")));
		CHECK_TRUE(status.Contains(TC("last_peer=127.0.0.1:")));
		CHECK_TRUE(status.Contains(TC("stage_age=")));
		logger.Info(TC("%s"), status.data);
		release.Set();
		listener.StopListen();
		status.Clear();
		listener.AppendListenStatus(status, port);
		CHECK_TRUE(status.Contains(TC("no listener")));
		return true;
	}

	UBA_TEST(Network, Sockets)
	{
		static constexpr u16 port = 1346;
		Atomic<u8> result = 0;
		NetworkBackendTcp tcp(logger.m_writer);
		Thread t([&]()
			{
				logger.Info(TC("Starting to Listen"));
				if (!tcp.StartListen(logger, port, TC("127.0.0.1"), [&](void* connection, const sockaddr& remoteSocketAddr)
					{
						logger.Info(TC("Listen got connection"));
						tcp.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
						tcp.SetRecvCallbacks(connection, &result, 1,
							[](void* context, const Guid& connectionUid, u8* headerData, void*& outBodyContext, u8*& outBodyData, u32& outBodySize)
							{
								*(Atomic<u8>*)context = *headerData;
								//wprintf(TC("Listen got data from peer: %u\n"), *headerData);
								return true;
							},
							nullptr, TC(""));
						return true;
					}))
					logger.Error(TC("Failed to listen"));

				return 0;
			});

		Sleep(100);
		logger.Info(TC("Starting to Connect"));
		if (!tcp.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr& remoteSocketAddr, bool* timedOut)
			{
				tcp.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
				tcp.SetRecvCallbacks(connection, &tcp, 1, [](void* context, const Guid& connectionUid, u8* headerData, void*& outBodyContext, u8*& outBodyData, u32& outBodySize) { return true; }, nullptr, TC(""));
				u8 b = 42;
				NetworkBackend::SendContext sc;
				if (!tcp.Send(logger, connection, &b, 1, sc, TC("")))
					logger.Error(TC("Failed to send"));
				return true;
			}, port))
			return logger.Error(TC("Failed to connect"));

		Sleep(200);
		t.Wait();

		CHECK_TRUEF(!(result != 42), TC("Failed to receive data"));

		return true;
	}

	UBA_TEST(Network, ClientServer)
	{
		auto& logWriter = logger.m_writer;
		NetworkBackendTcp networkBackend(logWriter);

		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logWriter);
		NetworkClient client(ctorSuccess, logWriter);

		server.RegisterService(1, [&](const ConnectionInfo& connectionInfo, const WorkContext& workContext, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				logger.Info(TC("Got ping!"));
				UBA_ASSERT(messageInfo.type == SessionMessageType_Ping);
				writer.WriteByte(42);
				return true;
			});

		auto ds = MakeGuard([&]() { networkBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUEF(server.StartListen(networkBackend, 1234), TC("Failed to listen"));
		Sleep(100);
		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUEF(client.Connect(networkBackend, TC("127.0.0.1"), 1234), TC("Failed to connect"));


		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteU32(32);
		StackBinaryReader<32> reader;
		CHECK_TRUEF(msg.Send(reader), TC("Failed to get message"));

		u8 value = reader.ReadByte();
		logger.Info(TC("Got value %u"), value);

		CHECK_TRUEF(server.SendKeepAlive(), TC("Failed to send keep alive"));
		Sleep(100);
		return true;
	}

	UBA_TEST(Network, ClientServerSendHandoff)
	{
		auto& logWriter = logger.m_writer;
		NetworkBackendTcp networkBackend(logWriter);

		bool ctorSuccess = true;
		NetworkServerCreateInfo nsci(logWriter);
		nsci.useThreadedSend = true;
		nsci.threadedSendHandoffMaxBytes = 1; // every response except one against an empty queue takes the budget-wait path
		NetworkServer server(ctorSuccess, nsci);
		NetworkClient client(ctorSuccess, logWriter);

		constexpr u32 BodySize = 4096;
		server.RegisterService(1, [&](const ConnectionInfo& connectionInfo, const WorkContext& workContext, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				u32 value = reader.ReadU32();
				for (u32 i = 0; i != BodySize; ++i)
					writer.WriteByte(u8(value + i));
				return true;
			});

		auto ds = MakeGuard([&]() { networkBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUEF(server.StartListen(networkBackend, 1234), TC("Failed to listen"));
		Sleep(100);
		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUEF(client.Connect(networkBackend, TC("127.0.0.1"), 1234), TC("Failed to connect"));

		for (u32 i = 0; i != 100; ++i)
		{
			StackBinaryWriter<128> writer;
			NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
			writer.WriteU32(i);
			StackBinaryReader<8192> reader;
			CHECK_TRUEF(msg.Send(reader), TC("Failed to get message %u"), i);
			CHECK_TRUEF(reader.GetLeft() == BodySize, TC("Wrong body size %llu for message %u"), reader.GetLeft(), i);
			for (u32 j = 0; j != BodySize; ++j)
				if (reader.ReadByte() != u8(i + j))
					return logger.Error(TC("Corrupt body at %u for message %u"), j, i);
		}
		return true;
	}

	UBA_TEST(Network, ClientServer2)
	{
		auto& logWriter = logger.m_writer;
		NetworkBackendTcp networkBackend(logWriter);

		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logWriter);
		NetworkClient client(ctorSuccess, logWriter);

		server.RegisterService(1, [&](const ConnectionInfo& connectionInfo, const WorkContext& workContext, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				logger.Info(TC("Got ping!"));
				UBA_ASSERT(messageInfo.type == SessionMessageType_Ping);
				writer.WriteByte(42);
				return true;
			});

		CHECK_TRUEF(client.StartListen(networkBackend, 1239), TC("Client failed to listen"));
		Sleep(100);
		auto ds = MakeGuard([&]() { networkBackend.StopListen(); server.DisconnectClients(); });
		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUEF(server.AddClient(networkBackend, TC("127.0.0.1"), 1239), TC("Server failed to connect"));
		CHECK_TRUEF(server.AddClient(networkBackend, TC("127.0.0.1"), 1239), TC("Server failed to connect second"));

		u64 time = GetTime();
		while (!client.GetConnectionCount())
		{
			CHECK_TRUEF(!(TimeToMs(GetTime() - time) > 4000), TC("Client failed to establish connection"));
			Sleep(100);
		}

		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteU32(32);
		StackBinaryReader<32> reader;
		CHECK_TRUEF(msg.Send(reader), TC("Failed to get message"));

		u8 value = reader.ReadByte();
		logger.Info(TC("Got value %u"), value);
		return true;
	}

	UBA_TEST(Network, ClientServerPendingHandshake)
	{
		ManualResetEvent versionReceived(EventCreate);
		ManualResetEvent disconnected(EventCreate);
		Atomic<bool> callbackSucceeded = false;
		Atomic<u32> callbackCount = 0;
		NetworkBackendTcp networkBackend(logger.m_writer);
		NetworkBackendTcp stalledPeer(logger.m_writer);
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logger.m_writer);
		NetworkClient client(ctorSuccess, logger.m_writer);
		auto cleanup = MakeGuard([&]() { client.Disconnect(); networkBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(ctorSuccess);
		client.RegisterOnDisconnected([&]() { networkBackend.StopListen(); disconnected.Set(); });

		server.RegisterService(1, [](const ConnectionInfo&, const WorkContext&, MessageInfo&, BinaryReader&, BinaryWriter& writer)
			{
				writer.WriteByte(42);
				return true;
			});
		client.RegisterOnConnected([&]()
			{
				// OnConnected must run off the receive thread: it can make synchronous requests.
				++callbackCount;
				StackBinaryWriter<128> writer;
				NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
				writer.WriteByte(0);
				StackBinaryReader<32> reader;
				callbackSucceeded = msg.Send(reader) && reader.ReadByte() == 42;
			});

		constexpr u16 port = 1240;
		CHECK_TRUE(client.StartListen(networkBackend, port, TC("127.0.0.1")));
		CHECK_TRUE(stalledPeer.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr&, bool*)
			{
				stalledPeer.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
				stalledPeer.SetRecvCallbacks(connection, &versionReceived, sizeof(u32) + sizeof(Guid),
					[](void* context, const Guid&, u8*, void*&, u8*&, u32&)
					{
						((ManualResetEvent*)context)->Set(); // Deliberately withhold the server's handshake reply.
						return true;
					}, nullptr, TC("TestReceiveVersion"));
				return true;
			}, port));
		CHECK_TRUE(versionReceived.IsSet(3000));
		CHECK_TRUE(client.GetConnectionCount() == 0);
		CHECK_TRUE(!client.IsOrWasConnected());

		CHECK_TRUE(server.AddClient(networkBackend, TC("127.0.0.1"), port));
		CHECK_TRUEF(client.IsConnected(3000), TC("Pending handshake blocked the next connection"));
		CHECK_TRUE(callbackSucceeded && callbackCount == 1);

		// The unanswered handshake must not contribute to the connected count.
		CHECK_TRUE(client.GetConnectionCount() == 1);
		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteByte(0);
		StackBinaryReader<32> reader;
		CHECK_TRUE(msg.Send(reader) && reader.ReadByte() == 42);
		server.DisconnectClients();
		CHECK_TRUE(disconnected.IsSet(3000)); // The disconnect callback can stop listening with another handshake pending.
		client.Disconnect();
		CHECK_TRUE(client.GetConnectionCount() == 0);
		return true;
	}

	UBA_TEST(Network, ClientServerPendingHandshakeShutdown)
	{
		ManualResetEvent versionReceived(EventCreate);
		NetworkBackendTcp networkBackend(logger.m_writer);
		NetworkBackendTcp stalledPeers(logger.m_writer);
		bool ctorSuccess = true;
		NetworkClient client(ctorSuccess, logger.m_writer);
		auto cleanup = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUE(ctorSuccess);
		constexpr u16 port = 1241;
		CHECK_TRUE(client.StartListen(networkBackend, port, TC("127.0.0.1")));
		// Leave a burst of handshake replies unanswered and cancel them together.
		for (u32 i = 0; i != 32; ++i)
		{
			versionReceived.Reset();
			CHECK_TRUE(stalledPeers.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr&, bool*)
				{
					stalledPeers.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
					stalledPeers.SetRecvCallbacks(connection, &versionReceived, sizeof(u32) + sizeof(Guid),
						[](void* context, const Guid&, u8*, void*&, u8*&, u32&)
						{
							((ManualResetEvent*)context)->Set();
							return true;
						}, nullptr, TC("TestReceiveVersion"));
					return true;
				}, port));
			CHECK_TRUE(versionReceived.IsSet(3000));
		}
		u64 start = GetTime();
		Thread disconnectThread([&]() { client.Disconnect(); return 0; });
		client.Disconnect(); // Both callers must join/cancel setup, even with no established connections.
		disconnectThread.Wait();
		CHECK_TRUEF(TimeToMs(GetTime() - start) < 3000, TC("Shutdown waited for handshake timeouts"));
		CHECK_TRUE(client.GetConnectionCount() == 0);
		return true;
	}

	UBA_TEST(Network, ClientServerFailedHandshakeThenCrypto)
	{
		ManualResetEvent handshakeReceived(EventCreate);
		NetworkBackendTcp networkBackend(logger.m_writer);
		NetworkBackendTcp failedPeer(logger.m_writer);
		constexpr u8 crypto[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
		NetworkClientCreateInfo ci(logger.m_writer);
		ci.cryptoKey128 = crypto;
		ci.workerCount = 1;
		bool ctorSuccess = true;
		NetworkClient client(ctorSuccess, ci);
		NetworkServer server(ctorSuccess, logger.m_writer);
		auto cleanup = MakeGuard([&]() { client.Disconnect(); networkBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(ctorSuccess);
		constexpr u16 port = 1242;
		CHECK_TRUE(client.StartListen(networkBackend, port, TC("127.0.0.1")));

		void* failedConnection = nullptr;
		CHECK_TRUE(failedPeer.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr&, bool*)
			{
				failedConnection = connection;
				failedPeer.SetDisconnectCallback(connection, nullptr, [](void*, const Guid&, void*) {});
				failedPeer.SetRecvCallbacks(connection, &handshakeReceived, 1,
					[](void* context, const Guid&, u8*, void*&, u8*&, u32&)
					{
						((ManualResetEvent*)context)->Set();
						return true;
					}, nullptr, TC("TestHandshake"));
				return true;
			}, port));
		CHECK_TRUE(handshakeReceived.IsSet(3000));
		failedPeer.Shutdown(failedConnection); // Disconnect before replying to the handshake.
		CHECK_TRUE(client.IsOrWasConnected(3000));
		CHECK_TRUE(!client.IsConnected() && client.GetConnectionCount() == 0);

		server.RegisterService(1, [](const ConnectionInfo&, const WorkContext&, MessageInfo&, BinaryReader&, BinaryWriter& writer)
			{
				writer.WriteByte(42);
				return true;
			});
		CHECK_TRUE(server.AddClient(networkBackend, TC("127.0.0.1"), port, crypto));
		CHECK_TRUE(client.IsConnected(3000));
		CHECK_TRUE(client.GetConnectionCount() == 1);
		// Stopping acceptance leaves the established encrypted connection usable.
		networkBackend.StopListen(port);
		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteByte(0);
		StackBinaryReader<32> reader;
		CHECK_TRUE(msg.Send(reader) && reader.ReadByte() == 42);
		return true;
	}

	UBA_TEST(Network, ClientServerMem)
	{
		auto& logWriter = logger.m_writer;
		NetworkBackendMemory networkBackend(logWriter);

		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logWriter);
		NetworkClient client(ctorSuccess, logWriter);

		server.RegisterService(1, [&](const ConnectionInfo& connectionInfo, const WorkContext& workContext, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				logger.Info(TC("Got ping!"));
				UBA_ASSERT(messageInfo.type == SessionMessageType_Ping);
				writer.WriteByte(42);
				return true;
			});

		auto ds = MakeGuard([&]() { server.DisconnectClients(); });
		CHECK_TRUEF(server.StartListen(networkBackend, 1234), TC("Failed to listen"));
		Sleep(100);
		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUEF(client.Connect(networkBackend, TC("127.0.0.1"), 1234), TC("Failed to connect"));


		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteU32(32);
		StackBinaryReader<32> reader;
		CHECK_TRUEF(msg.Send(reader), TC("Failed to get message"));

		u8 value = reader.ReadByte();
		CHECK_TRUEF(!(value != 42), TC("Got wrong value %u, expected 42"), value);
		logger.Info(TC("Got value %u"), value);
		return true;
	}

	UBA_TEST(Network, ClientServerCrypto)
	{
		auto& logWriter = logger.m_writer;
		NetworkBackendTcp networkBackend(logWriter);

		constexpr u8 crypto[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f };

		NetworkClientCreateInfo ci(logWriter);
		ci.cryptoKey128 = crypto;

		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, logWriter);
		NetworkClient client(ctorSuccess, ci);

		server.RegisterCryptoKey(crypto);

		server.RegisterService(1, [&](const ConnectionInfo& connectionInfo, const WorkContext& workContext, MessageInfo& messageInfo, BinaryReader& reader, BinaryWriter& writer)
			{
				logger.Info(TC("Got ping!"));
				CHECK_TRUE(reader.ReadU32() == 32);
				UBA_ASSERT(messageInfo.type == SessionMessageType_Ping);
				writer.WriteByte(42);
				writer.WriteGuid({});
				return true;
			});

		auto ds = MakeGuard([&]() { networkBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUEF(server.StartListen(networkBackend, 1234, TC("0.0.0.0"), true), TC("Failed to listen"));
		Sleep(100);
		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUEF(client.Connect(networkBackend, TC("127.0.0.1"), 1234), TC("Failed to connect"));


		{
			StackBinaryWriter<128> writer;
			NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
			writer.WriteU32(32);
			writer.WriteGuid({});
			StackBinaryReader<32> reader;
			CHECK_TRUEF(msg.Send(reader), TC("Failed to get message"));
			u8 value = reader.ReadByte();
			CHECK_TRUE(value == 42);
		}

		{
			StackBinaryWriter<128> writer;
			NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
			writer.WriteU32(32);
			StackBinaryReader<32> reader;
			ManualResetEvent ev(EventCreate);
			if (!msg.SendAsync(reader, [](bool error, void* userData) { ((ManualResetEvent*)userData)->Set(); }, &ev))
				return logger.Error(TC("Failed to get message"));
			ev.IsSet();
			CHECK_TRUE(msg.ProcessAsyncResults(reader));
			u8 value = reader.ReadByte();
			CHECK_TRUE(value == 42);
		}

		CHECK_TRUEF(server.SendKeepAlive(), TC("Failed to send keep alive"));
		Sleep(100);
		return true;
	}

	class WarningCountingLogWriter final : public LogWriter
	{
	public:
		WarningCountingLogWriter(LogWriter& writer) : m_writer(writer) {}
		virtual void BeginScope() override { m_writer.BeginScope(); }
		virtual void EndScope() override { m_writer.EndScope(); }
		virtual void Log(LogEntryType type, const tchar* str, u32 strLen, const tchar* prefix, u32 prefixLen) override
		{
			if (type <= LogEntryType_Warning)
				++m_warningCount;
			m_writer.Log(type, str, strLen, prefix, prefixLen);
		}

		Atomic<u32> m_warningCount = 0;

	private:
		LogWriter& m_writer;
	};

	static constexpr u32 ProbeWaitTimeoutMs = 5000;
	static constexpr u32 ProbeReceiveTimeoutSeconds = 2;
	static constexpr u8 ProbeCryptoKey[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f };
	static constexpr char ProbeHttpGet[] = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
	static constexpr u8 ProbeTlsClientHelloPrefix[] = { 0x16, 0x03, 0x01, 0x02, 0x00, 0x01, 0x00, 0x01, 0xfc, 0x03, 0x03 };

	static NetworkBackendTcpCreateInfo GracefulProbeInfo(LogWriter& writer)
	{
		NetworkBackendTcpCreateInfo info(writer);
		info.lingerOnConnect = true;
		return info;
	}

	static bool WaitUntil(const Function<bool()>& condition)
	{
		u64 start = GetTime();
		while (!condition())
		{
			if (TimeToMs(GetTime() - start) > ProbeWaitTimeoutMs)
				return false;
			Sleep(10);
		}
		return true;
	}

	// Raw tcp peer that sends data, optionally closes, and keeps reading until the server closes so disconnected fires after the server's disconnect callback.
	// disconnected must outlive probes, whose destructor can still run the disconnect callback.
	static bool SendProbe(LoggerWithWriter& logger, NetworkBackendTcp& probes, u16 port, const void* data, u32 dataSize, bool close, ManualResetEvent* disconnected = nullptr)
	{
		void* probeConnection = nullptr;
		if (!probes.Connect(logger, TC("127.0.0.1"), [&](void* connection, const sockaddr&, bool*)
			{
				probes.SetDisconnectCallback(connection, disconnected, [](void* context, const Guid&, void*) { if (context) ((ManualResetEvent*)context)->Set(); });
				probes.SetRecvCallbacks(connection, nullptr, 1, [](void*, const Guid&, u8*, void*&, u8*&, u32&) { return true; }, nullptr, TC("Probe"));
				probeConnection = connection;
				return true;
			}, port))
			return false;
		if (dataSize)
		{
			NetworkBackend::SendContext sendContext;
			if (!probes.Send(logger, probeConnection, data, dataSize, sendContext, TC("Probe")))
				return false;
		}
		if (close)
			probes.Shutdown(probeConnection);
		return true;
	}

	static bool PingServer(NetworkClient& client)
	{
		StackBinaryWriter<128> writer;
		NetworkMessage msg(client, 1, SessionMessageType_Ping, writer);
		writer.WriteByte(0);
		StackBinaryReader<32> reader;
		return msg.Send(reader) && reader.ReadByte() == 42;
	}

	static void RegisterPingService(NetworkServer& server)
	{
		server.RegisterService(1, [](const ConnectionInfo&, const WorkContext&, MessageInfo&, BinaryReader&, BinaryWriter& writer)
			{
				writer.WriteByte(42);
				return true;
			});
	}

	// Waits for one more non-UBA drop per probe and fails if a drop was counted twice
	class NonUbaDropCounter
	{
	public:
		NonUbaDropCounter(NetworkServer& server) : m_server(server) {}

		bool WaitForNextDrop()
		{
			++m_expectedCount;
			return WaitUntil([this]() { return m_server.GetNonUbaConnectionCount() >= m_expectedCount; }) && IsExpectedCount();
		}

		bool IsExpectedCount() { return m_server.GetNonUbaConnectionCount() == m_expectedCount; }

	private:
		NetworkServer& m_server;
		u64 m_expectedCount = 0;
	};

	// Probes that plaintext and crypto listeners both drop as non-UBA peers.
	// They close with FIN, because a reset can discard the unread bytes or fail the accept, and then the server never classifies the probe.
	static bool SendSharedNonUbaProbes(LoggerWithWriter& logger, NetworkBackendTcp& gracefulProbes, u16 port, NonUbaDropCounter& drops)
	{
		CHECK_TRUE(SendProbe(logger, gracefulProbes, port, nullptr, 0, true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Connect and close"));

		CHECK_TRUE(SendProbe(logger, gracefulProbes, port, ProbeHttpGet, sizeof(ProbeHttpGet) - 1, true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Http get"));

		CHECK_TRUE(SendProbe(logger, gracefulProbes, port, ProbeTlsClientHelloPrefix, sizeof(ProbeTlsClientHelloPrefix), true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Tls client hello"));

		// On a crypto listener these are a non-marker first byte followed by a close before the rest of the version
		static_assert((SystemNetworkVersion & 0xffu) != EncryptionHandshakeMarker); // Low byte, sent first
		u32 version = SystemNetworkVersion;
		for (u32 partialSize = 1; partialSize != sizeof(version); ++partialSize)
		{
			CHECK_TRUE(SendProbe(logger, gracefulProbes, port, &version, partialSize, true));
			CHECK_TRUEF(drops.WaitForNextDrop(), TC("Partial version of %u bytes"), partialSize);
		}
		return true;
	}

	UBA_TEST(Network, NonUbaPeersLogNoWarnings)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		NetworkBackendTcp serverBackend(countingWriter);
		NetworkBackendTcp probes(logger.m_writer);
		NetworkBackendTcp gracefulProbes(GracefulProbeInfo(logger.m_writer));
		NetworkBackendTcp clientBackend(logger.m_writer);
		NetworkServerCreateInfo nsci(countingWriter);
		nsci.receiveTimeoutSeconds = ProbeReceiveTimeoutSeconds;
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, nsci);
		NetworkClient client(ctorSuccess, logger.m_writer);
		CHECK_TRUE(ctorSuccess);
		RegisterPingService(server);

		constexpr u16 port = 1250;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, port, TC("127.0.0.1")));

		NonUbaDropCounter drops(server);
		CHECK_TRUE(SendSharedNonUbaProbes(logger, gracefulProbes, port, drops));

		u8 noise[64];
		for (u32 i = 0; i != sizeof(noise); ++i)
			noise[i] = u8(0xa5 ^ (i * 31));
		u32 noiseVersion;
		memcpy(&noiseVersion, noise, sizeof(noiseVersion));
		CHECK_TRUE(noise[0] != EncryptionHandshakeMarker && noiseVersion > SystemNetworkVersionRoute + PlausibleNetworkVersionMargin);
		CHECK_TRUE(SendProbe(logger, gracefulProbes, port, noise, sizeof(noise), true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Noise"));

		CHECK_TRUE(SendProbe(logger, probes, port, nullptr, 0, false));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Idle"));

		CHECK_TRUEF(countingWriter.m_warningCount == 0, TC("Non-UBA peers logged %u warnings"), countingWriter.m_warningCount.load());

		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUE(client.Connect(clientBackend, TC("127.0.0.1"), port));
		CHECK_TRUE(PingServer(client));
		CHECK_TRUEF(drops.IsExpectedCount(), TC("Non-UBA count changed after the UBA client connected (%llu)"), server.GetNonUbaConnectionCount());
		CHECK_TRUEF(countingWriter.m_warningCount == 0, TC("UBA client logged %u warnings"), countingWriter.m_warningCount.load());
		return true;
	}

	UBA_TEST(Network, UbaPeerVersionMismatchWarns)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		ManualResetEvent disconnected(EventCreate);
		NetworkBackendTcp serverBackend(countingWriter);
		NetworkBackendTcp probes(logger.m_writer);
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, countingWriter);
		CHECK_TRUE(ctorSuccess);

		constexpr u16 port = 1251;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, port, TC("127.0.0.1")));

		u32 version = SystemNetworkVersionMin - 1;
		CHECK_TRUE(SendProbe(logger, probes, port, &version, sizeof(version), false, &disconnected));
		CHECK_TRUE(disconnected.IsSet(ProbeWaitTimeoutMs));
		CHECK_TRUEF(countingWriter.m_warningCount == 1, TC("Expected 1 warning, got %u"), countingWriter.m_warningCount.load());
		CHECK_TRUE(server.GetNonUbaConnectionCount() == 0);
		return true;
	}

	UBA_TEST(Network, NonUbaPeersOnCryptoListener)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		ManualResetEvent plainDisconnected(EventCreate);
		ManualResetEvent wrongKeyDisconnected(EventCreate);
		ManualResetEvent plainVersionDisconnected(EventCreate);
		NetworkBackendTcp serverBackend(countingWriter);
		NetworkBackendTcp probes(logger.m_writer);
		NetworkBackendTcp gracefulProbes(GracefulProbeInfo(logger.m_writer));
		NetworkBackendTcp clientBackend(logger.m_writer);
		NetworkServerCreateInfo nsci(countingWriter);
		nsci.receiveTimeoutSeconds = ProbeReceiveTimeoutSeconds;
		NetworkClientCreateInfo ci(logger.m_writer);
		ci.cryptoKey128 = ProbeCryptoKey;
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, nsci);
		NetworkClient client(ctorSuccess, ci);
		CHECK_TRUE(ctorSuccess);
		CHECK_TRUE(server.RegisterCryptoKey(ProbeCryptoKey));
		RegisterPingService(server);

		constexpr u16 port = 1252;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, port, TC("127.0.0.1"), true));

		NonUbaDropCounter drops(server);
		CHECK_TRUE(SendSharedNonUbaProbes(logger, gracefulProbes, port, drops));

		constexpr u32 PartialBodySize = 32;
		u8 partialHandshake[1 + PartialBodySize] = { EncryptionHandshakeMarker };
		CHECK_TRUE(SendProbe(logger, gracefulProbes, port, partialHandshake, sizeof(partialHandshake), true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Partial handshake"));

		CHECK_TRUEF(countingWriter.m_warningCount == 0, TC("Non-UBA peers logged %u warnings"), countingWriter.m_warningCount.load());

		{
			StackBinaryWriter<64> plainHandshake;
			plainHandshake.WriteU32(SystemNetworkVersion);
			plainHandshake.WriteGuid({});
			CHECK_TRUE(SendProbe(logger, probes, port, plainHandshake.GetData(), u32(plainHandshake.GetPosition()), false, &plainDisconnected));
			CHECK_TRUE(plainDisconnected.IsSet(ProbeWaitTimeoutMs));
			CHECK_TRUEF(countingWriter.m_warningCount == 1, TC("Plain UBA handshake: expected 1 warning, got %u"), countingWriter.m_warningCount.load());
		}

		{
			constexpr u8 wrongKey[] = { 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f };
			CryptoKey key = Crypto::CreateKey(logger, wrongKey);
			CHECK_TRUE(key != InvalidCryptoKey);
			auto keyGuard = MakeGuard([&]() { Crypto::DestroyKey(key); });
			u8 wrongKeyHandshake[1 + sizeof(EncryptionHandshakeString)];
			wrongKeyHandshake[0] = EncryptionHandshakeMarker;
			memcpy(wrongKeyHandshake + 1, EncryptionHandshakeString, sizeof(EncryptionHandshakeString));
			Guid initVector;
			CHECK_TRUE(Crypto::Encrypt(logger, key, wrongKeyHandshake + 1, sizeof(EncryptionHandshakeString), initVector));
			CHECK_TRUE(SendProbe(logger, probes, port, wrongKeyHandshake, sizeof(wrongKeyHandshake), false, &wrongKeyDisconnected));
			CHECK_TRUE(wrongKeyDisconnected.IsSet(ProbeWaitTimeoutMs));
			CHECK_TRUEF(countingWriter.m_warningCount == 2, TC("Wrong key handshake: expected 2 warnings, got %u"), countingWriter.m_warningCount.load());
		}

		{
			u32 version = SystemNetworkVersion;
			CHECK_TRUE(SendProbe(logger, probes, port, &version, sizeof(version), false, &plainVersionDisconnected));
			CHECK_TRUE(plainVersionDisconnected.IsSet(ProbeWaitTimeoutMs));
			CHECK_TRUEF(countingWriter.m_warningCount == 3, TC("Plain version: expected 3 warnings, got %u"), countingWriter.m_warningCount.load());
		}

		CHECK_TRUEF(drops.IsExpectedCount(), TC("UBA peers changed the non-UBA count (%llu)"), server.GetNonUbaConnectionCount());

		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUE(client.Connect(clientBackend, TC("127.0.0.1"), port));
		CHECK_TRUE(PingServer(client));
		CHECK_TRUEF(drops.IsExpectedCount(), TC("Non-UBA count changed after the UBA client connected (%llu)"), server.GetNonUbaConnectionCount());
		CHECK_TRUEF(countingWriter.m_warningCount == 3, TC("Expected 3 warnings in total, got %u"), countingWriter.m_warningCount.load());
		return true;
	}

	UBA_TEST(Network, CryptoClientOnPlainListenerWarns)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		NetworkBackendTcp serverBackend(countingWriter);
		NetworkBackendTcp clientBackend(logger.m_writer);
		NetworkClientCreateInfo ci(logger.m_writer);
		ci.cryptoKey128 = ProbeCryptoKey;
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, countingWriter);
		NetworkClient client(ctorSuccess, ci);
		CHECK_TRUE(ctorSuccess);

		constexpr u16 port = 1253;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, port, TC("127.0.0.1")));

		auto dg = MakeGuard([&]() { client.Disconnect(); });
		u64 connectStart = GetTime();
		CHECK_TRUE(!client.Connect(clientBackend, TC("127.0.0.1"), port));
		u64 connectTimeMs = TimeToMs(GetTime() - connectStart);
		CHECK_TRUEF(connectTimeMs < ProbeWaitTimeoutMs, TC("Rejected connect took %llu ms"), connectTimeMs);
		CHECK_TRUEF(countingWriter.m_warningCount == 1, TC("Expected 1 warning, got %u"), countingWriter.m_warningCount.load());
		CHECK_TRUE(server.GetNonUbaConnectionCount() == 0);
		return true;
	}

	UBA_TEST(Network, PlainClientOnCryptoListenerWarns)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		WarningCountingLogWriter clientWriter(logger.m_writer);
		NetworkBackendTcp serverBackend(countingWriter);
		NetworkBackendTcp clientBackend(logger.m_writer);
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, countingWriter);
		NetworkClient client(ctorSuccess, clientWriter);
		CHECK_TRUE(ctorSuccess);
		CHECK_TRUE(server.RegisterCryptoKey(ProbeCryptoKey));

		constexpr u16 port = 1254;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, port, TC("127.0.0.1"), true));

		auto dg = MakeGuard([&]() { client.Disconnect(); });
		CHECK_TRUE(!client.Connect(clientBackend, TC("127.0.0.1"), port));
		// The server can reset the connection before the client reads the rejection, and the client then fails without logging
		CHECK_TRUEF(clientWriter.m_warningCount <= 1, TC("Client expected at most 1 error for the rejected connect, got %u"), clientWriter.m_warningCount.load());
		CHECK_TRUEF(countingWriter.m_warningCount == 1, TC("Expected 1 warning, got %u"), countingWriter.m_warningCount.load());
		CHECK_TRUE(server.GetNonUbaConnectionCount() == 0);
		return true;
	}

	#if PLATFORM_WINDOWS
	UBA_TEST(Network, NonUbaPeersOnIocpListeners)
	{
		WarningCountingLogWriter countingWriter(logger.m_writer);
		NetworkBackendTcpCreateInfo serverInfo(countingWriter);
		serverInfo.iocpWorkerCount = 1;
		NetworkBackendTcp serverBackend(serverInfo);
		NetworkBackendTcp gracefulProbes(GracefulProbeInfo(logger.m_writer));
		bool ctorSuccess = true;
		NetworkServer server(ctorSuccess, countingWriter);
		CHECK_TRUE(ctorSuccess);
		CHECK_TRUE(server.RegisterCryptoKey(ProbeCryptoKey));

		constexpr u16 plainPort = 1255;
		constexpr u16 cryptoPort = 1256;
		auto ds = MakeGuard([&]() { serverBackend.StopListen(); server.DisconnectClients(); });
		CHECK_TRUE(server.StartListen(serverBackend, plainPort, TC("127.0.0.1")));
		CHECK_TRUE(server.StartListen(serverBackend, cryptoPort, TC("127.0.0.1"), true));

		NonUbaDropCounter drops(server);
		CHECK_TRUE(SendProbe(logger, gracefulProbes, plainPort, ProbeHttpGet, sizeof(ProbeHttpGet) - 1, true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Http get on plain listener"));
		CHECK_TRUE(SendProbe(logger, gracefulProbes, cryptoPort, ProbeHttpGet, sizeof(ProbeHttpGet) - 1, true));
		CHECK_TRUEF(drops.WaitForNextDrop(), TC("Http get on crypto listener"));
		CHECK_TRUEF(countingWriter.m_warningCount == 0, TC("Non-UBA peers logged %u warnings"), countingWriter.m_warningCount.load());
		return true;
	}

	UBA_TEST(Network, BlockedSendTeardown)
	{
		// A peer that accepts but never reads parks the sender inside a blocking send() holding sendLock. Shutdown has to
		// release it instead of waiting for a drain that never comes, with the status thread polling that lock meanwhile.
		constexpr u16 port = 1245;
		WSADATA wsaData;
		CHECK_TRUE(WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
		auto wsaCleanup = MakeGuard([]() { WSACleanup(); });
		SOCKET listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		CHECK_TRUE(listenSocket != INVALID_SOCKET);
		auto closeListen = MakeGuard([&]() { closesocket(listenSocket); });
		sockaddr_in addr = {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		CHECK_TRUE(bind(listenSocket, (sockaddr*)&addr, sizeof(addr)) == 0);
		CHECK_TRUE(listen(listenSocket, 1) == 0);

		NetworkBackendTcpCreateInfo info(logger.m_writer);
		info.forceBlockingSockets = true;
		info.useOverlappedSend = false;
		info.statusUpdateSeconds = 1;
		ManualResetEvent disconnected(EventCreate); // Outlives client, whose destructor can still run the disconnect callback
		void* connection = nullptr;
		NetworkBackendTcp client(info);
		u64 clientCreateTime = GetTime();

		CHECK_TRUE(client.Connect(logger, TC("127.0.0.1"), [&](void* c, const sockaddr&, bool*)
			{
				client.SetDisconnectCallback(c, &disconnected, [](void* context, const Guid&, void*) { ((ManualResetEvent*)context)->Set(); });
				client.SetRecvCallbacks(c, nullptr, 1, [](void*, const Guid&, u8*, void*&, u8*&, u32&) { return true; }, nullptr, TC("BlockedSend"));
				connection = c;
				return true;
			}, port));

		SOCKET peer = accept(listenSocket, nullptr, nullptr);
		CHECK_TRUE(peer != INVALID_SOCKET);
		auto closePeer = MakeGuard([&]() { closesocket(peer); });
		int recvBufferSize = 64 * 1024;
		setsockopt(peer, SOL_SOCKET, SO_RCVBUF, (const char*)&recvBufferSize, sizeof(recvBufferSize));

		ManualResetEvent sendReturned(EventCreate);
		Atomic<u64> sendCount = 0;
		Thread sender([&]()
			{
				Vector<u8> data(32 * 1024 * 1024);
				while (true)
				{
					NetworkBackend::SendContext sendContext;
					if (!client.Send(logger, connection, data.data(), u32(data.size()), sendContext, TC("BlockedSend")))
						break;
					++sendCount;
				}
				sendReturned.Set();
				return 0;
			});

		u64 lastCount = ~0ull;
		u32 unchangedMs = 0;
		for (u32 waitedMs = 0; waitedMs < 5000 && unchangedMs < 300 && !sendReturned.IsSet(0); waitedMs += 50)
		{
			Sleep(50);
			u64 count = sendCount;
			unchangedMs = count == lastCount ? unchangedMs + 50 : 0;
			lastCount = count;
		}
		bool sendBlocked = unchangedMs >= 300 && !sendReturned.IsSet(0);

		// The status thread first ticks a second after creation, and has to find sendLock taken to cover its TryEnter
		while (TimeToMs(GetTime() - clientCreateTime) < 1200)
			Sleep(50);

		client.Shutdown(connection);
		bool sendReleased = sendReturned.IsSet(10000);
		bool disconnectCalled = disconnected.IsSet(10000);

		closePeer.Execute(); // A send that shutdown failed to release fails here instead of hanging the join
		sender.Wait();

		CHECK_TRUEF(sendBlocked, TC("Send never blocked, so a blocked send was not exercised"));
		CHECK_TRUEF(sendReleased, TC("Shutdown did not release the blocked send"));
		CHECK_TRUE(disconnectCalled);
		return true;
	}

	static bool RunNoWaitSendWhileBlocked(LoggerWithWriter& logger, u16 port, bool blockingSockets, bool threadedSend)
	{
		// A recv thread answering a keepalive must not wait behind another send that is stuck on a peer that stops
		// reading; the peer can be waiting for that recv thread to read before it reads again
		WSADATA wsaData;
		CHECK_TRUE(WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
		auto wsaCleanup = MakeGuard([]() { WSACleanup(); });
		SOCKET listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		CHECK_TRUE(listenSocket != INVALID_SOCKET);
		auto closeListen = MakeGuard([&]() { closesocket(listenSocket); });
		sockaddr_in addr = {};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(port);
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		CHECK_TRUE(bind(listenSocket, (sockaddr*)&addr, sizeof(addr)) == 0);
		CHECK_TRUE(listen(listenSocket, 1) == 0);

		NetworkBackendTcpCreateInfo info(logger.m_writer);
		info.forceBlockingSockets = blockingSockets;
		info.useOverlappedSend = false;
		ManualResetEvent disconnected(EventCreate); // Outlives client, whose destructor can still run the disconnect callback
		void* connection = nullptr;
		NetworkBackendTcp client(info);

		CHECK_TRUE(client.Connect(logger, TC("127.0.0.1"), [&](void* c, const sockaddr&, bool*)
			{
				client.SetDisconnectCallback(c, &disconnected, [](void* context, const Guid&, void*) { ((ManualResetEvent*)context)->Set(); });
				client.SetRecvCallbacks(c, nullptr, 1, [](void*, const Guid&, u8*, void*&, u8*&, u32&) { return true; }, nullptr, TC("NoWaitSend"));
				if (threadedSend)
					client.SetThreadedSend(c);
				connection = c;
				return true;
			}, port));

		SOCKET peer = accept(listenSocket, nullptr, nullptr);
		CHECK_TRUE(peer != INVALID_SOCKET);
		auto closePeer = MakeGuard([&]() { closesocket(peer); });
		int recvBufferSize = 64 * 1024;
		setsockopt(peer, SOL_SOCKET, SO_RCVBUF, (const char*)&recvBufferSize, sizeof(recvBufferSize));

		ManualResetEvent sendReturned(EventCreate);
		Atomic<u64> sendCount = 0;
		Thread sender([&]()
			{
				Vector<u8> data(32 * 1024 * 1024);
				while (true)
				{
					NetworkBackend::SendContext sendContext;
					if (!client.Send(logger, connection, data.data(), u32(data.size()), sendContext, TC("BlockedSend")))
						break;
					++sendCount;
				}
				sendReturned.Set();
				return 0;
			});

		u64 lastCount = ~0ull;
		u32 unchangedMs = 0;
		for (u32 waitedMs = 0; waitedMs < 5000 && unchangedMs < 300 && !sendReturned.IsSet(0); waitedMs += 50)
		{
			Sleep(50);
			u64 count = sendCount;
			unchangedMs = count == lastCount ? unchangedMs + 50 : 0;
			lastCount = count;
		}
		bool sendBlocked = unchangedMs >= 300 && !sendReturned.IsSet(0);

		ManualResetEvent noWaitReturned(EventCreate);
		Atomic<bool> noWaitResult = false;
		Thread noWaitSender([&]()
			{
				u8 data[6] = { SystemMessageType_KeepAlive, 0, 1, 0, 0, 0 };
				NetworkBackend::SendContext sendContext(NetworkBackend::SendFlags_NoWait);
				noWaitResult = client.Send(logger, connection, data, sizeof(data), sendContext, TC("NoWaitSend"));
				noWaitReturned.Set();
				return 0;
			});
		bool noWaitReturnedInTime = noWaitReturned.IsSet(2000);

		client.Shutdown(connection);
		bool sendReleased = sendReturned.IsSet(10000);
		bool disconnectCalled = disconnected.IsSet(10000);

		closePeer.Execute(); // A send that shutdown failed to release fails here instead of hanging the join
		sender.Wait();
		noWaitSender.Wait();

		CHECK_TRUEF(sendBlocked, TC("Send never blocked, so a blocked send was not exercised"));
		CHECK_TRUEF(noWaitReturnedInTime, TC("NoWait send waited behind the blocked send"));
		CHECK_TRUE(noWaitResult);
		CHECK_TRUEF(sendReleased, TC("Shutdown did not release the blocked send"));
		CHECK_TRUE(disconnectCalled);
		return true;
	}

	UBA_TEST(Network, NoWaitSendWhileBlocked)
	{
		CHECK_TRUEF(RunNoWaitSendWhileBlocked(logger, 1246, true, false), TC("Blocking sockets"));
		CHECK_TRUEF(RunNoWaitSendWhileBlocked(logger, 1247, false, false), TC("Non-blocking sockets"));
		CHECK_TRUEF(RunNoWaitSendWhileBlocked(logger, 1248, false, true), TC("Threaded send"));
		return true;
	}
	#endif
}
