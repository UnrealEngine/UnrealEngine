// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;


namespace SheetsHelper;

public class SheetsUtils
{
	private static DateTime QuotaTimeStart = new DateTime(0);
	private static int QuotaRequestCount = 0;
	private static int MAX_QUERY_COUNT = 100;
	private static int MAX_QUERY_SECONDS = 100;

	// Synchronous method that should be called before Any Google Sheets Query
	// to ensure that a given test instance doesn't push over the limit by itself
	public static void TryCheckQuotaSync()
	{
		DateTime RequestStart = DateTime.Now;
		TimeSpan DiffTime = RequestStart - QuotaTimeStart;

		QuotaRequestCount++;
		if (DiffTime.TotalSeconds > MAX_QUERY_SECONDS)
		{
			// it's been long enough, so we just restart our time-counter
			QuotaTimeStart = RequestStart;
			QuotaRequestCount = 1;
		}
		else
		{
			if (QuotaRequestCount > MAX_QUERY_COUNT)
			{
				// Sleep the remaining time plus one second for safety
				int RemainingMilliseconds = (101 * 1000) - (int)DiffTime.TotalMilliseconds;
				Console.Write(string.Format("Waiting on Google Sheets quota for {0} milliseconds...", RemainingMilliseconds));
				Thread.Sleep(RemainingMilliseconds);
				Console.WriteLine("Complete!");
				QuotaRequestCount -= MAX_QUERY_COUNT;
			}
		}

		Console.WriteLine(string.Format("RequestCount: {0},  QuotaTime: {1}", QuotaRequestCount, (DateTime.Now - QuotaTimeStart).TotalSeconds));
	}

	/// <summary>
	/// Converts a zero-based index into a string in A1 notation. Example: ColumnIndex = 27 should return "AB".
	/// </summary>
	public static string ColumnIndexToA1(int ColumnIndex)
	{
		string A1String = "";
		int Base = 26;
		int RemainingValue = ColumnIndex;
		while (RemainingValue >= 0)
		{
			int RemainderDigit = RemainingValue % Base;
			A1String = (char)(RemainderDigit + 65) + A1String; // (char)65 = 'A'
			RemainingValue = (RemainingValue / Base) - 1;
		}

		return A1String;
	}
}
