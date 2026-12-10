// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace Jupiter
{
	public static class StringUtils
	{
		public static int GetHexVal(char hex)
		{
			return hex - (hex < 58 ? 48 : hex < 97 ? 55 : 87);
		}

		public static string FormatAsHexString(byte[] data)
		{
			return Convert.ToHexString(data);
		}

		public static string FormatAsHexLowerString(Span<byte> data)
		{
			return Convert.ToHexStringLower(data);
		}

		public static byte[] ToHashFromHexString(string hex)
		{
			if (hex.Length % 2 == 1)
			{
				throw new Exception("The binary key cannot have an odd number of digits");
			}

			byte[] arr = new byte[hex.Length >> 1];

			for (int i = 0; i < hex.Length >> 1; ++i)
			{
				arr[i] = (byte)((StringUtils.GetHexVal(hex[i << 1]) << 4) + StringUtils.GetHexVal(hex[(i << 1) + 1]));
			}

			return arr;
		}
	}
}
