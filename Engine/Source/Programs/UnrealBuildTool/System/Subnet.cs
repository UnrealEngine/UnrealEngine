// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;

namespace UnrealBuildTool
{
	/// <summary>
	/// Represents an IP subnet
	/// </summary>
	class Subnet
	{
		/// <summary>
		/// The prefix address
		/// </summary>
		public IPAddress Prefix
		{
			get;
			private set;
		}

		/// <summary>
		/// Number of bits that need to match in an IP address for this subnet
		/// </summary>
		public int MaskBits
		{
			get;
			private set;
		}

		/// <summary>
		/// Bytes corresponding to the prefix address
		/// </summary>
		readonly byte[] _prefixBytes;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="prefix">The prefix IP address</param>
		/// <param name="maskBits">Number of bits to match for this subnet</param>
		public Subnet(IPAddress prefix, int maskBits)
		{
			Prefix = prefix;
			_prefixBytes = prefix.GetAddressBytes();
			MaskBits = maskBits;
		}

		/// <summary>
		/// Parses a subnet from a string
		/// </summary>
		/// <param name="text">The string to parse</param>
		/// <returns>New subnet that was parsed</returns>
		public static Subnet Parse(string text)
		{
			int slashIdx = text.IndexOf('/', StringComparison.Ordinal);
			IPAddress address = IPAddress.Parse(text.AsSpan(0, slashIdx));
			return new Subnet(address, Int32.Parse(text.Substring(slashIdx + 1)));
		}

		/// <summary>
		/// Checks if this subnet contains the given address
		/// </summary>
		/// <param name="address">IP address to test</param>
		/// <returns>True if the subnet contains this address</returns>
		public bool Contains(IPAddress address)
		{
			return Contains(address.GetAddressBytes());
		}

		/// <summary>
		/// Checks if this subnet contains the given address bytes
		/// </summary>
		/// <param name="bytes">Bytes of the IP address to text</param>
		/// <returns>True if the subnet contains this address</returns>
		public bool Contains(byte[] bytes)
		{
			if (bytes.Length != _prefixBytes.Length)
			{
				return false;
			}

			int index = 0;
			int remainingBits = MaskBits;

			// Check all the full bytes first
			for (; remainingBits >= 8; remainingBits -= 8)
			{
				if (bytes[index] != _prefixBytes[index])
				{
					return false;
				}
				index++;
			}

			// Check the remaining bits
			if (remainingBits > 0)
			{
				int lastMaskByte = ((1 << remainingBits) - 1) << (8 - remainingBits);
				if ((bytes[index] & lastMaskByte) != (_prefixBytes[index] & lastMaskByte))
				{
					return false;
				}
			}

			return true;
		}

		/// <summary>
		/// Formats this subnet as text
		/// </summary>
		/// <returns>String representation of the subnet</returns>
		public override string ToString()
		{
			return String.Format("{0}/{1}", Prefix, MaskBits);
		}
	}
}
