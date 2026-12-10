// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using System;
using System.Buffers.Binary;
using System.Diagnostics.CodeAnalysis;
using System.Linq;

namespace EpicGames.IoStore
{
	/// <summary>
	/// Addressable chunk types stored in an I/O store, mirroring the C++ <c>EIoChunkType</c>.
	/// </summary>
	[SuppressMessage("Design", "CA1028:Enum Storage should be Int32", Justification = "Interop: Match the original cpp enum")]
	public enum IoChunkType : byte
	{
		/// <summary>Not a valid chunk type.</summary>
		Invalid					= 0,

		/// <summary>Serialized export bundle data for a package (the package's primary cooked data).</summary>
		ExportBundleData		= 1,

		/// <summary>Default streaming bulkdata (.ubulk)</summary>
		BulkData				= 2,

		/// <summary>Optional streaming bulkdata (.uptnl).</summary>
		OptionalBulkData		= 3,

		/// <summary>Memory mapped streaming (.m.ubulk).</summary>
		MemoryMappedBulkData	= 4,

		/// <summary>Serialized script (native class) objects.</summary>
		ScriptObjects			= 5,

		/// <summary>The header describing the contents of a container.</summary>
		ContainerHeader			= 6,

		/// <summary>An arbitrary external file referenced by name.</summary>
		ExternalFile			= 7,

		/// <summary>A shader code library index.</summary>
		ShaderCodeLibrary		= 8,

		/// <summary>An individual shader code entry.</summary>
		ShaderCode				= 9,

		/// <summary>A package store entry describing how to load a package.</summary>
		PackageStoreEntry		= 10,

		/// <summary>Derived data.</summary>
		DerivedData				= 11,

		/// <summary>Editor-only derived data.</summary>
		EditorDerivedData		= 12,

		/// <summary>A package resource.</summary>
		PackageResource			= 13,

		/// <summary>Precompiled shader cache data.</summary>
		PrecompiledShaderCache	= 14,

		/// <summary>The highest valid chunk type value for use when iterating</summary>
		MAX						= PrecompiledShaderCache
	};

	/// <summary>
	/// Utility methods for <see cref="IoChunkType"/>.
	/// </summary>
	public static class IoChunkTypeExtensions
	{
		/// <summary>
		/// Returns whether the chunk type addresses a bulkdata related IoChunk or not.
		/// </summary>
		public static bool IsBulkDataType(this IoChunkType ioChunkType)
		{
			return ioChunkType == IoChunkType.BulkData
				|| ioChunkType == IoChunkType.OptionalBulkData
				|| ioChunkType == IoChunkType.MemoryMappedBulkData;
		}
	}

	/// <summary>
	/// The decoded components of an <see cref="IoChunkId"/> that addresses a bulk data chunk.
	/// </summary>
	/// <param name="PackageId">The package that owns the bulk data.</param>
	/// <param name="MultiOutputIndexEnabled">Whether the multi-output (optional segment) index is enabled.</param>
	/// <param name="BulkDataCookedIndex">The cooked output group the bulk data belongs to.</param>
	/// <param name="IoChunkType">The bulk data chunk type.</param>
	public record BulkDataIoChunkId(PackageId PackageId, bool MultiOutputIndexEnabled, BulkDataCookedIndex BulkDataCookedIndex, IoChunkType IoChunkType)
	{

	}

	/// <summary>
	/// The decoded components of an <see cref="IoChunkId"/> that addresses a package's data chunk.
	/// </summary>
	/// <param name="PackageId">The package the chunk belongs to.</param>
	public record PackageDataChunkId(PackageId PackageId)
	{

	}

	/// <summary>
	/// Identifies a chunk of data within an I/O store, mirroring the C++ <c>FIoChunkId</c>. A chunk ID is a
	/// 12-byte value: an 8-byte owner ID (e.g. an <see cref="IoStore.PackageId"/>), a 2-byte chunk index, a
	/// 1-byte chunk group, and a 1-byte <see cref="IoStore.IoChunkType"/>.
	/// </summary>
	public sealed class IoChunkId : IEquatable<IoChunkId>
	{
		/// <summary>
		/// Initializes an invalid (all-zero) chunk ID.
		/// </summary>
		public IoChunkId()
		{

		}

		/// <summary>
		/// Initializes a chunk ID from a compact binary object ID. An all-zero object ID produces an invalid chunk ID.
		/// </summary>
		/// <param name="objectId">The 12-byte object ID holding the chunk ID bytes.</param>
		/// <exception cref="ArgumentException">Thrown when <paramref name="objectId"/> is not 12 bytes long.</exception>
		public IoChunkId(CbObjectId objectId)
		{
			if (objectId == CbObjectId.Zero)
			{
				return;
			}

			Byte[] dataArray = objectId.ToByteArray();
			if (dataArray.Length != 12)
			{
				throw new ArgumentException("Invalid object ID", nameof(objectId));
			}

			_data = dataArray;
		}

		/// <summary>
		/// Initializes a chunk ID from a compact binary field by reading it as an object ID.
		/// </summary>
		/// <param name="field">The compact binary field holding the chunk ID.</param>
		public IoChunkId(CbField field)
			: this(field.AsObjectId())
		{

		}

		private IoChunkId(Byte[] data)
		{
			if (data.Length != 12)
			{
				throw new ArgumentException("Invalid chunk ID data", nameof(data));
			}

			_data = data;
		}

		/// <summary>
		/// Creates a package data I/O chunk ID for the specified package ID.
		/// </summary>
		public static IoChunkId CreatePackageDataChunkId(PackageId packageId)
		{
			Byte[] data = new Byte[12];
			BinaryPrimitives.WriteUInt64LittleEndian(data, packageId.Value);
			data[11] = (byte)IoChunkType.ExportBundleData;
			return new IoChunkId(data);
		}

		/// <summary>
		/// Creates an I/O chunk ID that references a bulk data chunk.
		/// </summary>
		/// <param name="chunkId">The package ID.</param>
		/// <param name="multiOutputIndexEnabled">Whether the multi-output index is enabled.</param>
		/// <param name="chunkGroup">The bulk data cooked index.</param>
		/// <param name="ioChunkType">The chunk type. Must be a bulk data type.</param>
		public static IoChunkId CreateBulkDataIoChunkId(ulong chunkId, bool multiOutputIndexEnabled, byte chunkGroup, IoChunkType ioChunkType)
		{
			Byte[] data = new Byte[12];
			BinaryPrimitives.WriteUInt64LittleEndian(data, chunkId);
			data[9] = multiOutputIndexEnabled ? (byte)1 : (byte)0;
			data[10] = chunkGroup;
			data[11] = (byte)ioChunkType;
			return new IoChunkId(data);
		}

		/// <summary>
		/// Creates an I/O chunk ID from a 24-character hexadecimal string.
		/// </summary>
		/// <returns>The corresponding I/O chunk ID, or an invalid ID if the input is not in the correct format.</returns>
		public static IoChunkId FromString(string hex)
		{
			if (hex == null || hex.Length != 24)
			{
				return new IoChunkId();
			}
			try
			{
				return new IoChunkId(Convert.FromHexString(hex));
			}
			catch (FormatException)
			{
				return new IoChunkId();
			}
		}

		/// <summary>
		/// Returns a value indicating whether this chunk ID is valid, i.e. it has data and at least one non-zero byte.
		/// </summary>
		[MemberNotNullWhen(true, nameof(_data))]
		public bool IsValid()
		{
			return _data != null && _data.Any(b => b != 0);
		}

		/// <summary>
		/// Returns the chunk ID as a 24-character uppercase hexadecimal string.
		/// </summary>
		public override string ToString()
		{
			return _data != null ? Convert.ToHexString(_data).ToUpperInvariant() : new string('0', 24);
		}

		/// <summary>
		/// Returns whether both chunk IDs hold the same bytes. All invalid chunk IDs compare equal.
		/// </summary>
		public bool Equals(IoChunkId? other) => other is not null && Bytes.SequenceEqual(other.Bytes);

		/// <inheritdoc/>
		public override bool Equals(object? obj) => Equals(obj as IoChunkId);

		/// <summary>
		/// Returns a hash of all 12 bytes. CbObjectId only hashes the first 4 bytes, which would give every chunk
		/// of a package the same hash.
		/// </summary>
		public override int GetHashCode()
		{
			ReadOnlySpan<Byte> bytes = Bytes;
			return HashCode.Combine(BinaryPrimitives.ReadUInt64LittleEndian(bytes), BinaryPrimitives.ReadUInt32LittleEndian(bytes[8..]));
		}

		/// <summary>
		/// Test two chunk IDs for equality
		/// </summary>
		public static bool operator ==(IoChunkId? lhs, IoChunkId? rhs) => lhs is null ? rhs is null : lhs.Equals(rhs);

		/// <summary>
		/// Test two chunk IDs for inequality
		/// </summary>
		public static bool operator !=(IoChunkId? lhs, IoChunkId? rhs) => !(lhs == rhs);

		/// <summary>
		/// Gets the decoded bulk data components of this chunk ID. Only meaningful when this ID addresses a bulk data chunk.
		/// </summary>
		public BulkDataIoChunkId AsBulkData => new(PackageId, MultiOutputIndexEnabled, BulkDataCookedIndex, IoChunkType);

		/// <summary>
		/// Gets the decoded package data components of this chunk ID.
		/// </summary>
		public PackageDataChunkId AsPackage => new(PackageId);

		/// <summary>
		/// Gets this chunk ID as a compact binary object ID, or <see cref="CbObjectId.Zero"/> if it is invalid.
		/// </summary>
		public CbObjectId AsObjectId =>
			IsValid()
				? new CbObjectId(_data)
				: CbObjectId.Zero;

		/// <summary>
		/// Gets whether the multi-output (optional segment) index is enabled. Meaningful for any chunk ID that
		/// belongs to a package, both the package's export data and its bulk data, as an optional segment is
		/// cooked as a second set of chunks for the same <see cref="IoStore.PackageId"/>.
		/// </summary>
		public bool MultiOutputIndexEnabled => IsValid() && (_data[9] & 0x01) != 0;

		private PackageId PackageId =>
			IsValid()
				? new PackageId(BitConverter.ToUInt64(_data, 0))
				: new PackageId();

		private BulkDataCookedIndex BulkDataCookedIndex =>
			IsValid()
				? new BulkDataCookedIndex(_data[10])
				: new BulkDataCookedIndex((byte)0);

		private IoChunkType IoChunkType =>
			IsValid() && _data[11] <= (byte)IoChunkType.MAX
				? (IoChunkType)_data[11]
				: IoChunkType.Invalid;

		/// <summary>
		/// Gets the 12 bytes of the chunk ID, or 12 zero bytes when there is no data, so that every invalid chunk ID
		/// compares and hashes the same.
		/// </summary>
		private ReadOnlySpan<Byte> Bytes => _data ?? s_zeroBytes;

		private static readonly Byte[] s_zeroBytes = new Byte[12];

		private readonly Byte[]? _data;
	}
}
