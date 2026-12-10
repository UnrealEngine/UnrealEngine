// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text;

namespace UnrealBuildTool
{
	/// <summary>
	/// Parser for ASN.1 BER formats (eg. iOS mobile provisions)
	/// </summary>
	static class Asn
	{
		public enum FieldTag
		{
			EOC = 0,
			BOOLEAN = 1,
			INTEGER = 2,
			OCTET_STRING = 4,
			NULL = 5,
			OBJECT_IDENTIFIER = 6,
			SEQUENCE = 16,
			SET = 17,
			PRINTABLE_STRING = 19,
		}

		public struct FieldInfo
		{
			public int TagClass;
			public bool Primitive;
			public FieldTag Tag;
			public int Length;
		}

		public static class ObjectIdentifier
		{
			public static readonly int[] CountryName = [2, 5, 4, 6];
			public static readonly int[] OrganizationName = [2, 5, 4, 10];
			public static readonly int[] Pkcs7_SignedData = [1, 2, 840, 113549, 1, 7, 2];
			public static readonly int[] Pkcs7_Data = [1, 2, 840, 113549, 1, 7, 1];
		}

		static readonly List<KeyValuePair<int[], string>> s_knownObjectIdentifiers =
		[
			new KeyValuePair<int[], string>(ObjectIdentifier.CountryName, "CountryName"),
			new KeyValuePair<int[], string>(ObjectIdentifier.OrganizationName, "OrganizationName"),
			new KeyValuePair<int[], string>(ObjectIdentifier.Pkcs7_SignedData, "Pkcs7-SignedData"),
			new KeyValuePair<int[], string>(ObjectIdentifier.Pkcs7_Data, "Pkcs7-Data"),
		];

		public static FieldInfo ReadField(BinaryReader reader)
		{
			// Read the type and length
			int type = reader.ReadByte();
			int length = ReadLength(reader);

			// Unpack the type
			FieldInfo field = new();
			field.TagClass = (type >> 6);
			field.Primitive = (type & 0x20) == 0;
			field.Tag = (FieldTag)(type & 0x1f);
			field.Length = length;
			return field;
		}

		public static void SkipValue(BinaryReader reader, FieldInfo field)
		{
			if (field.Primitive)
			{
				reader.BaseStream.Seek(field.Length, SeekOrigin.Current);
			}
		}

		public static int ReadInteger(BinaryReader reader, int length)
		{
			int value = 0;
			for (int idx = 0; idx < length; idx++)
			{
				value = (value << 8) | (int)reader.ReadByte();
			}
			return value;
		}

		public static int ReadLength(BinaryReader reader)
		{
			int count = (int)reader.ReadByte();
			if (count <= 0x7f)
			{
				return count;
			}
			else
			{
				return ReadInteger(reader, count & 0x7f);
			}
		}

		public static int[] ReadObjectIdentifier(BinaryReader reader, int length)
		{
			byte[] data = reader.ReadBytes(length);

			List<int> values = [(int)data[0] / 40, (int)data[0] % 40];
			for (int idx = 1; idx < data.Length; idx++)
			{
				int value = (int)data[idx] & 0x7f;
				while (((int)data[idx] & 0x80) != 0)
				{
					value = (value << 7) | ((int)data[++idx] & 0x7f);
				}
				values.Add(value);
			}
			return [.. values];
		}

		public static string GetObjectIdentifierName(int[] values)
		{
			string? description;
			if (!TryGetObjectIdentifierName(values, out description))
			{
				description = String.Format("Unknown ({0})", String.Join(", ", values.Select(x => x.ToString())));
			}
			return description;
		}

		public static bool TryGetObjectIdentifierName(int[] values, [NotNullWhen(true)] out string? name)
		{
			foreach (KeyValuePair<int[], string> knownObjectIdentifier in s_knownObjectIdentifiers)
			{
				if (Enumerable.SequenceEqual(values, knownObjectIdentifier.Key))
				{
					name = knownObjectIdentifier.Value;
					return true;
				}
			}

			name = null;
			return false;
		}

		public static void Dump(BinaryReader reader, string indent)
		{
			FieldInfo field = ReadField(reader);

			// If it's a primitive type, unpack the value
			string descriptionSuffix = "";
			if (field.Primitive)
			{
				if (field.Length > 0)
				{
					string description;
					switch (field.Tag)
					{
						case FieldTag.INTEGER:
							description = String.Format("{0}", ReadInteger(reader, field.Length));
							break;
						case FieldTag.OBJECT_IDENTIFIER:
							description = GetObjectIdentifierName(ReadObjectIdentifier(reader, field.Length));
							break;
						case FieldTag.PRINTABLE_STRING:
							description = Encoding.ASCII.GetString(reader.ReadBytes(field.Length));
							break;
						default:
							reader.ReadBytes(field.Length);
							description = "unknown";
							break;
					}
					descriptionSuffix = String.Format(" = {0}", description);
				}
			}

			// Print the contents/name of this element
			Console.WriteLine("{0}{1}{2}", indent, field.Tag, descriptionSuffix);

			// If it's not a primitive, print the contents
			if (!field.Primitive)
			{
				long endOffset = reader.BaseStream.Position + field.Length;
				while (reader.BaseStream.Position < endOffset)
				{
					Dump(reader, indent + "  ");
				}
			}
		}
	}
}
