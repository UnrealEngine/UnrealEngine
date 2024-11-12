// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers;
using System.IO.Pipelines;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Transports;
using EpicGames.Horde.Tests.Compute;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests;

[TestClass]
public sealed class AesTransportTests : IAsyncDisposable
{
	private readonly byte[] _key;
	private readonly MemoryComputeTransport _memoryTransport;
	private readonly AesTransport _aesTransport;
	private readonly Random _random = new(42);
	private readonly int[] _bufferSizes = [1, 2, 3, 5, 10, 20, 2000, 20000, 2000000];
	
	public AesTransportTests()
	{
		_key = AesTransport.CreateKey();
		_memoryTransport = new MemoryComputeTransport();
		_aesTransport = new AesTransport(_memoryTransport, _key);
	}
	
	public async ValueTask DisposeAsync()
	{
		await _memoryTransport.DisposeAsync();
		await _aesTransport.DisposeAsync();
	}
	
	[TestMethod]
	public async Task SendAndReceive_VariousBufferSizesOverTcp_SuccessfullyTransferredAsync()
	{
		using CancellationTokenSource cts = new(10000);
		(Socket clientSocket, Socket serverSocket) = await ComputeSocketTests.CreateSocketsAsync(cts.Token);
		await using TcpTransport clientTransport = new(clientSocket);
		await using TcpTransport serverTransport = new(serverSocket);
		await using AesTransport encryptedClient = new(clientTransport, _key);
		await using AesTransport encryptedServer = new(serverTransport, _key);
		
		foreach (int bufferSize in _bufferSizes)
		{
			await SendAndReceiveAsync(encryptedClient, encryptedServer, bufferSize, cts.Token);
		}
	}
	
	[TestMethod]
	public async Task SendAndReceive_VariousBufferSizesInMemory_SuccessfullyTransferredAsync()
	{
		using CancellationTokenSource cts = new(10000);
		await using MemoryComputeTransport memTransport = new();
		await using AesTransport encryptedClient = new(memTransport, _key);
		await using AesTransport encryptedServer = new(memTransport, _key);
		
		foreach (int bufferSize in _bufferSizes)
		{
			await SendAndReceiveAsync(encryptedClient, encryptedServer, bufferSize, cts.Token);
		}
	}
	
	private async Task SendAndReceiveAsync(AesTransport client, AesTransport server, int bufferSize, CancellationToken cancellationToken)
	{
		// Arrange
		byte[] sentData = new byte[bufferSize];
		_random.NextBytes(sentData);
		byte[] serverReceivedData = new byte[sentData.Length];
		byte[] clientReceivedData = new byte[sentData.Length];
		
		// Act
		await client.SendAsync(sentData, cancellationToken);
		await server.SendAsync(sentData, cancellationToken);
		int serverBytesRead = await server.RecvAsync(serverReceivedData, cancellationToken);
		int clientBytesRead = await client.RecvAsync(clientReceivedData, cancellationToken);
		
		// Assert
		Assert.AreEqual(sentData.Length, serverBytesRead);
		Assert.AreEqual(sentData.Length, clientBytesRead);
		CollectionAssert.AreEqual(sentData, serverReceivedData);
		CollectionAssert.AreEqual(sentData, clientReceivedData);
	}
	
	[TestMethod]
	public async Task Constructor_InvalidKeyLength_ThrowsArgumentExceptionAsync()
	{
		await Assert.ThrowsExceptionAsync<ArgumentException>(async () =>
		{
			byte[] invalidKey = new byte[16];
			await using AesTransport _ = new (_memoryTransport, invalidKey);
		});
	}
	
	[TestMethod]
	public async Task MarkComplete_PropagatedToInnerTransportAsync()
	{
		// Act
		await _aesTransport.MarkCompleteAsync(CancellationToken.None);
		
		// Assert
		Assert.IsTrue(_memoryTransport.IsCompleted);
	}
}

// Helper class for testing
internal class MemoryComputeTransport : ComputeTransport
{
	private readonly Pipe _pipe;
	public bool IsCompleted { get; private set; }
	
	public MemoryComputeTransport()
	{
		PipeOptions options = new(pauseWriterThreshold: 10 * 1024 * 1024); // Must fit buffer sizes being tested
		_pipe = new Pipe(options);
	}
	
	/// <inheritdoc/>
	public override async ValueTask<int> RecvAsync(Memory<byte> buffer, CancellationToken cancellationToken)
	{
		ReadResult result = await _pipe.Reader.ReadAsync(cancellationToken);
		
		if (result.Buffer.IsEmpty && result.IsCompleted)
		{
			return 0;
		}
		
		int bytesToCopy = (int)Math.Min(buffer.Length, result.Buffer.Length);
		result.Buffer.Slice(0, bytesToCopy).CopyTo(buffer.Span);
		_pipe.Reader.AdvanceTo(result.Buffer.GetPosition(bytesToCopy));
		
		return bytesToCopy;
	}
	
	/// <inheritdoc/>
	public override async ValueTask SendAsync(ReadOnlySequence<byte> buffer, CancellationToken cancellationToken)
	{
		foreach (ReadOnlyMemory<byte> segment in buffer)
		{
			FlushResult result = await _pipe.Writer.WriteAsync(segment, cancellationToken);
			if (result.IsCompleted)
			{
				break;
			}
		}
	}
	
	/// <inheritdoc/>
	public override async ValueTask MarkCompleteAsync(CancellationToken cancellationToken)
	{
		IsCompleted = true;
		await _pipe.Writer.CompleteAsync();
	}
	
	/// <inheritdoc/>
	public override async ValueTask DisposeAsync()
	{
		await _pipe.Writer.CompleteAsync();
		await _pipe.Reader.CompleteAsync();
		GC.SuppressFinalize(this);
	}
}