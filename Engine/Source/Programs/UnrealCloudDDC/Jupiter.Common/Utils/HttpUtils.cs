// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using System.Net.Http;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;

namespace Jupiter.Common.Utils
{
	public static class HttpExtensions
	{
		public static async Task<T> ReadAsCompactBinaryAsync<T>(this HttpContent content)
		{
			await using Stream s = await content.ReadAsStreamAsync();
			byte[] b = await s.ReadAllBytesAsync();
			return CbSerializer.Deserialize<T>(b);
		}
	}
}
