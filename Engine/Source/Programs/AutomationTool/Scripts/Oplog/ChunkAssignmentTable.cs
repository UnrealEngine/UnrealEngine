// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Data;
using System.IO;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Defines the canonical schema for the chunk assignment <see cref="DataTable"/> and
	/// provides helpers for creating the table and inserting rows.
	/// <para>
	/// Each row represents a single cooked file (one package may produce multiple rows when
	/// it has associated .ubulk / .uptnl bulk-data files).
	/// </para>
	/// </summary>
	public static class ChunkAssignmentTable
	{
		public const string ColPackage           = "Package";
		public const string ColClass             = "Class";
		public const string ColPakChunkId        = "pakchunk_id";
		public const string ColPakChunkName      = "pakchunk_name";
		public const string ColDeliveryType      = "delivery_type";
		public const string ColFilename          = "filename";
		public const string ColSize              = "size";
		public const string ColFiletype          = "filetype";
		public const string ColEncryptionKeyGuid = "encryption_key_guid";
		public const string ColCompressed        = "compressed";
		public const string ColEncrypted         = "encrypted";
		public const string ColIsUncooked        = "is_uncooked";

		/// <summary>
		/// Creates an empty <see cref="DataTable"/> with the canonical chunk-assignment schema.
		/// </summary>
		public static DataTable CreateEmpty()
		{
			var table = new DataTable("ChunkAssignment");

			table.Columns.Add(ColPackage,           typeof(string));
			table.Columns.Add(ColClass,             typeof(string));
			table.Columns.Add(ColPakChunkId,        typeof(int));
			table.Columns.Add(ColPakChunkName,      typeof(string));
			table.Columns.Add(ColDeliveryType,      typeof(string));
			table.Columns.Add(ColFilename,          typeof(string));
			table.Columns.Add(ColSize,              typeof(long));
			table.Columns.Add(ColFiletype,          typeof(string));
			table.Columns.Add(ColEncryptionKeyGuid, typeof(string));
			table.Columns.Add(ColCompressed,        typeof(bool));
			table.Columns.Add(ColEncrypted,         typeof(bool));
			table.Columns.Add(ColIsUncooked,        typeof(bool));

			return table;
		}

		/// <summary>
		/// Appends one file row to <paramref name="table"/>.
		/// </summary>
		public static void AddRow(
			DataTable table,
			string package,
			string className,
			int pakChunkId,
			string deliveryType,
			string filename,
			long size,
			string encryptionKeyGuid = "",
			bool isUncooked = false)
		{
			DataRow row = table.NewRow();
			row[ColPackage]				= package;
			row[ColClass]				= className;
			row[ColPakChunkId]			= pakChunkId;
			row[ColPakChunkName]		= PakChunkName(pakChunkId);
			row[ColDeliveryType]		= deliveryType;
			row[ColFilename]			= filename;
			row[ColSize]				= size;
			row[ColFiletype]			= Path.GetExtension(filename);
			row[ColEncryptionKeyGuid]	= encryptionKeyGuid;
			row[ColEncrypted]			= !string.IsNullOrEmpty(encryptionKeyGuid);
			row[ColCompressed]			= false;
			row[ColIsUncooked]			= isUncooked;
			table.Rows.Add(row);
		}

		/// <summary>
		/// Sets <c>pakchunk_id</c> and keeps <c>pakchunk_name</c> consistent.
		/// </summary>
		public static void SetPakChunkId(DataRow row, int pakChunkId)
		{
			row[ColPakChunkId]   = pakChunkId;
			row[ColPakChunkName] = PakChunkName(pakChunkId);
		}

		/// <summary>
		/// Sets <paramref name="col"/> to <paramref name="value"/> and updates any columns
		/// derived from it.  Callers do not need to know which columns are derived.
		/// </summary>
		public static void SetField(DataRow row, DataColumn col, object value)
		{
			row[col] = value;
			if (string.Equals(col.ColumnName, ColPakChunkId, StringComparison.OrdinalIgnoreCase))
			{
				row[ColPakChunkName] = PakChunkName((int)value);
			}
		}

		private static string PakChunkName(int pakChunkId) => $"pakchunk{pakChunkId}";
	}
#nullable disable
}
