// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.AspNetCore.Http;

namespace Jupiter.Implementation
{
	public static class CommonHeaders
	{
		public const string HashHeaderSHA1Name = "X-Jupiter-Sha1";
		public const string HashHeaderName = "X-Jupiter-IoHash";

		public const string LastAccessHeaderName = "X-Jupiter-LastAccess";

		public const string InlinePayloadHash = "X-Jupiter-InlinePayloadHash";

		public const string ExecutingJob = "X-Jupiter-ExecutingJob";

		public const string AllowOverwrite = "X-Jupiter-Allow-Overwrite";
		public const string ForceDataStore = "X-Jupiter-Force-DataStore";
		public const string ForceConsistentRead = "X-Jupiter-Force-Consistent-Read";
		public const string StorageChecked = "X-Jupiter-Storage-Checked";
	}

	/// <summary>Reads the current request's best-effort DataStore selection without retaining its HttpContext.</summary>
	public sealed class DataStoreRequestPolicy(IHttpContextAccessor httpContextAccessor)
	{
		public bool UseDataStore => Boolean.TryParse(httpContextAccessor.HttpContext?.Request.Headers[CommonHeaders.ForceDataStore].ToString(), out bool requested) && requested;
	}
}
