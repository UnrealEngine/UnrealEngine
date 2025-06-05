// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Security.Cryptography;
using System.Threading;

namespace EpicGames.Horde.Compute;

/// <summary>
/// Provides AES encryption and decryption functionality compatible with Unreal Build Accelerator (UBA) communication protocol.
/// Uses AES-128 in CBC mode with zero IV and no padding. Thread-safe through thread-local AES instances.
/// </summary>
public class UbaCrypto : IDisposable
{
	private const int AesBlockSize = 16;
	private readonly ThreadLocal<Aes> _aes;
	private bool _disposed;
	
	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="key">The 128-bit (16 byte) AES encryption key.</param>
	/// <exception cref="ArgumentException"></exception>
	public UbaCrypto(byte[] key)
	{
		if (key is not { Length: 16 })
		{
			throw new ArgumentException("Key must be exactly 16 bytes");
		}
		
		_aes = new ThreadLocal<Aes>(() =>
		{
			Aes aes = Aes.Create();
			aes.Key = key;
			aes.Mode = CipherMode.CBC;
			aes.Padding = PaddingMode.None;
			return aes;
		});
	}
	
	/// <summary>
	/// Encrypts the specified data
	/// </summary>
	/// <param name="data">The data to encrypt. Can be any length.</param>
	/// <returns>
	/// A byte array containing the encrypted data. The array length matches the input length.
	/// Only complete 16-byte blocks are encrypted; remaining bytes are left unmodified.
	/// </returns>
	public byte[] Encrypt(byte[] data)
	{
		if (data == null || data.Length == 0)
		{
			throw new ArgumentException("Data cannot be null or empty");
		}
		
		byte[] result = new byte[data.Length];
		Array.Copy(data, result, data.Length);
		
		int alignedSize = (data.Length / AesBlockSize) * AesBlockSize;
		if (alignedSize > 0)
		{
			Aes aes = _aes.Value ?? throw new Exception("Failed to acquire thread-local AES instance");

			// Use zero IV to match BCrypt behavior with nullptr IV
			aes.IV = new byte[AesBlockSize]; // All zeros
			
			using ICryptoTransform encryptor = aes.CreateEncryptor();
			byte[] alignedData = new byte[alignedSize];
			Array.Copy(result, alignedData, alignedSize);
			
			byte[] encrypted = encryptor.TransformFinalBlock(alignedData, 0, alignedSize);
			Array.Copy(encrypted, result, alignedSize);
		}
		
		return result;
	}
	
	/// <summary>
	/// Decrypts the specified data.
	/// </summary>
	/// <param name="data">The data to decrypt. Can be any length.</param>
	/// <returns>
	/// A byte array containing the decrypted data. The array length matches the input length.
	/// Only complete 16-byte blocks are decrypted; remaining bytes are left unmodified.
	/// </returns>
	public byte[] Decrypt(byte[] data)
	{
		if (data == null || data.Length == 0)
		{
			throw new ArgumentException("Data cannot be null or empty");
		}
		
		byte[] result = new byte[data.Length];
		Array.Copy(data, result, data.Length);
		
		int alignedSize = (data.Length / AesBlockSize) * AesBlockSize;
		if (alignedSize > 0)
		{
			Aes aes = _aes.Value ?? throw new Exception("Failed to acquire thread-local AES instance");
			
			// Use zero IV to match BCrypt behavior with nullptr IV
			aes.IV = new byte[AesBlockSize]; // All zeros
			
			using ICryptoTransform decryptor = aes.CreateDecryptor();
			byte[] alignedData = new byte[alignedSize];
			Array.Copy(result, alignedData, alignedSize);
			
			byte[] decrypted = decryptor.TransformFinalBlock(alignedData, 0, alignedSize);
			Array.Copy(decrypted, result, alignedSize);
		}
		
		return result;
	}
	
	/// <inheritdoc />
	public void Dispose()
	{
		Dispose(true);
		GC.SuppressFinalize(this);
	}
	
	/// <summary>
	/// Dispose
	/// </summary>
	protected virtual void Dispose(bool disposing)
	{
		if (!_disposed)
		{
			if (disposing)
			{
				_aes.Dispose();
			}
			_disposed = true;
		}
	}
}

