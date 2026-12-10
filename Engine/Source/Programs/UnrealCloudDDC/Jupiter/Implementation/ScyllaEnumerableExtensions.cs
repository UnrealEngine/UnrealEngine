// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Cassandra;
using Jupiter.Common;

namespace Jupiter.Implementation;

internal static class ScyllaEnumerableExtensions
{
	/// <summary>
	/// Iterates a Cassandra/Scylla mapper result set, translating query errors raised while the driver
	/// auto-pages through results into <see cref="RemoteServiceException"/>.
	///
	/// The result of <c>Mapper.FetchAsync</c> only fetches the first page when awaited; subsequent pages are
	/// fetched lazily during enumeration, so a <see cref="QueryExecutionException"/> can be thrown while
	/// advancing the enumerator rather than from the original await. A caller that yields its
	/// results cannot wrap that enumeration in a try/catch (C# forbids <c>yield return</c> inside a try with a
	/// catch clause), so this helper drives the enumerator and performs the translation instead.
	///
	/// Note: the initial fetch should still be wrapped in its own try/catch by the caller - this only covers
	/// errors raised during paging.
	/// </summary>
	public static IEnumerable<T> EnumerateWithScyllaErrorHandling<T>(this IEnumerable<T> source)
	{
		using IEnumerator<T> enumerator = source.GetEnumerator();
		while (true)
		{
			T item;
			try
			{
				if (!enumerator.MoveNext())
				{
					break;
				}

				item = enumerator.Current;
			}
			catch (Exception e) when (e is QueryExecutionException or TimeoutException)
			{
				throw new RemoteServiceException("Error communicating with Scylla", e);
			}

			yield return item;
		}
	}
}
